#include "vke/GameProcess.hpp"

#include "vke/Entity.hpp"
#include "vke/File.hpp"
#include "vke/Trace.hpp"
#include <nlohmann/json.hpp>

#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <thread>

extern char** environ;

namespace vke {
namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {
// The worker updates this one-page record before entering each user hook.
// The signal handler only needs to store registers, never allocate or unwind
// through the driver, script or a damaged C++ runtime.
struct Record {
    char script[128], hook[48], entity[128], file[512], library[2048];
    uint64_t uuid;
    int line;
    uintptr_t base, pc;
    double time;
    volatile sig_atomic_t signal;
};
Record* current = nullptr;

Record* map(const fs::path& path, bool create) {
    int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC | (create ? O_CREAT | O_EXCL : 0), 0600);
    if (fd < 0) return nullptr;
    void* memory = MAP_FAILED;
    if (!create || !ftruncate(fd, sizeof(Record)))
        memory = ::mmap(nullptr, sizeof(Record), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    ::close(fd);
    return memory == MAP_FAILED ? nullptr : static_cast<Record*>(memory);
}

void fault(int signal, siginfo_t*, void* context) {
    const auto* cpu = static_cast<ucontext_t*>(context);
#if defined(__x86_64__)
    current->pc = cpu->uc_mcontext.gregs[REG_RIP];
#elif defined(__aarch64__)
    current->pc = cpu->uc_mcontext.pc;
#endif
    current->signal = signal;
    _exit(128 + signal);
}

void entering(const detail::Hook& call) {
    auto copy = [](auto& dst, const char* text) {
        std::snprintf(dst, sizeof(dst), "%s", text ? text : "");
    };
    copy(current->script, call.script);
    copy(current->hook, call.hook);
    copy(current->entity, call.actor ? call.actor->name.c_str() : nullptr);
    current->uuid = call.actor ? call.actor->uuid() : 0;
    copy(current->file, call.file);
    current->line = call.line;
}

struct Scratch {
    fs::path dir;
    Record* record = nullptr;
    ~Scratch() {
        if (record) ::munmap(record, sizeof(Record));
        std::error_code ec;
        if (!dir.empty()) fs::remove_all(dir, ec);
    }
};

// Redirect both channels so arbitrary printf from scripts never contaminates
// the JSON or MCP stream. Use exec, even from the multi-threaded editor.
pid_t start(const std::vector<std::string>& command, const fs::path& output) {
    std::vector<char*> argv;
    for (const auto& arg : command) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, output.c_str(), O_CREAT | O_TRUNC | O_WRONLY, 0600);
    posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO, STDERR_FILENO);
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&attr, 0);
    pid_t pid = -1;
    const int err = posix_spawnp(&pid, argv.front(), &actions, &attr, argv.data(), environ);
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&actions);
    if (err) throw std::runtime_error("Cannot run " + command.front() + ": " + std::strerror(err));
    return pid;
}

std::pair<int, bool> waitFor(pid_t pid, double seconds) {
    using namespace std::chrono;
    const auto until = steady_clock::now() + duration<double>(seconds);
    int status = 0;
    bool timedOut = false;
    for (;;) {
        const pid_t result = waitpid(pid, &status, WNOHANG);
        if (result == pid) break;
        if (result == -1 && errno != EINTR) throw std::runtime_error("Cannot wait for game worker");
        if (steady_clock::now() >= until) {
            if (!timedOut) {
                // Capture the program counter of a looping script.
                ::kill(pid, SIGUSR1);
                timedOut = true;
                std::this_thread::sleep_for(milliseconds(25));
                continue;
            }
            ::kill(-pid, SIGKILL);
            while (::waitpid(pid, &status, 0) == -1 && errno == EINTR) {}
            break;
        }
        std::this_thread::sleep_for(milliseconds(3));
    }
    if (timedOut) ::kill(-pid, SIGKILL);
    return {status, timedOut};
}

json crash(const Scratch& work, const fs::path& root, int status, bool timedOut) {
    const auto& r = *work.record;
    const int signal = r.signal ? int(r.signal) : WIFSIGNALED(status) ? WTERMSIG(status) : 0;
    std::string file = r.file;
    int line = r.line;
    if (r.pc > r.base && r.base && *r.library) {
        std::ostringstream address;
        address << "0x" << std::hex << (r.pc - r.base);
        const auto location = work.dir / "location";
        try {
            const auto pid = start({"addr2line", "-e", r.library, address.str()}, location);
            const auto result = waitFor(pid, 2);
            std::string info;
            std::getline(std::ifstream(location), info);
            const auto sep = info.rfind(':');
            if (!result.first && sep != std::string::npos && std::atoi(info.c_str() + sep + 1) > 0) {
                file = info.substr(0, sep);
                line = std::atoi(info.c_str() + sep + 1);
            }
        } catch (const std::exception&) {} // retain registration site if binutils is unavailable
    }
    if (fs::path(file).is_absolute()) file = fs::path(file).lexically_relative(root).generic_string();
    std::string problem = timedOut ? "Game timed out" : "Game crashed";
    if (!timedOut && signal) problem += std::string(" (") + strsignal(signal) + ")";
    if (*r.script) problem += std::string(" in ") + r.script + "." + r.hook;
    if (*r.entity) problem += std::string(" on ") + r.entity;
    if (!file.empty()) problem += " at " + file + ":" + std::to_string(line);
    char id[17];
    std::snprintf(id, sizeof(id), "%016llx", static_cast<unsigned long long>(r.uuid));
    json d{{"severity", "error"}, {"code", timedOut ? "timeout" : "crash"}, {"message", problem},
           {"file", file}, {"line", line}, {"script", r.script}, {"hook", r.hook}, {"time", r.time},
           {"signal", signal}, {"entity", {{"id", id}, {"name", r.entity}}},
           {"suggestion", timedOut ? "Bound the loop or increase --timeout." : "Check the reported hook and its inputs."}};
    return {{"ok", false}, {"exit", 3}, {"error", problem}, {"diagnostics", json::array({d})}};
}
} // namespace

json runGame(const fs::path& project, json request, double timeoutSeconds) try {
    if (!(timeoutSeconds > 0 && std::isfinite(timeoutSeconds)))
        throw std::runtime_error("Timeout must be finite and positive");
    Scratch work;
    std::string pattern = (fs::temp_directory_path() / "vke-run-XXXXXX").string();
    if (!::mkdtemp(pattern.data())) throw std::runtime_error("Cannot create worker directory");
    work.dir = pattern;
    work.record = map(work.dir / "record", true);
    if (!work.record) throw std::runtime_error("Cannot create worker crash record");
    const auto root = fs::absolute(project).lexically_normal();
    request["project"] = root.string();
    std::string data, error;
    if (!writeFileAtomic(work.dir / "request.json", request.dump(), error)) throw std::runtime_error(error);
    const auto runner = fs::read_symlink("/proc/self/exe").parent_path() / "vke-runner";
    const auto pid = start({runner.string(), work.dir.string()}, work.dir / "log");
    const auto [status, expired] = waitFor(pid, timeoutSeconds);
    auto result = json::parse(readFile(work.dir / "result.json", data) ? data : "", nullptr, false);
    if (expired || !WIFEXITED(status) || WEXITSTATUS(status) != 0 || !result.is_object())
        result = crash(work, root, status, expired);
    std::ifstream log(work.dir / "log");
    std::array<char, 8192> head{};
    log.read(head.data(), head.size());
    if (log.gcount()) result["output"] = std::string(head.data(), size_t(log.gcount()));
    return result;
} catch (const std::exception& e) {
    return {{"ok", false}, {"error", e.what()}, {"exit", 1}};
}

namespace detail {
json openRun(const fs::path& scratch) {
    ::prctl(PR_SET_PDEATHSIG, SIGKILL);
    current = map(scratch / "record", false);
    if (!current) throw std::runtime_error("Missing crash record");
    struct sigaction action{};
    action.sa_sigaction = fault;
    action.sa_flags = SA_SIGINFO | SA_RESETHAND;
    sigemptyset(&action.sa_mask);
    for (int signal : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGUSR1})
        ::sigaction(signal, &action, nullptr);
    observeHook = entering;
    std::string data;
    if (!readFile(scratch / "request.json", data)) throw std::runtime_error("Missing worker request");
    return json::parse(data);
}

void registerLibrary(const fs::path& library, const void* symbol) {
    if (!current) return;
    Dl_info info{};
    if (!::dladdr(symbol, &info)) return;
    current->base = reinterpret_cast<uintptr_t>(info.dli_fbase);
    std::snprintf(current->library, sizeof(current->library), "%s", library.c_str());
}

void workerTime(double seconds) {
    if (current) current->time = seconds;
}
} // namespace detail
} // namespace vke
