#include "vke/GameProcess.hpp"

#include "../net/Lockstep.hpp"
#include "vke/Entity.hpp"
#include "vke/File.hpp"
#include "vke/Trace.hpp"
#include <nlohmann/json.hpp>

#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <ucontext.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <memory>
#include <sstream>
#include <thread>
#include <utility>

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
// `socket`, if any, becomes file descriptor 3 of the new process.
pid_t start(const std::vector<std::string>& command, const fs::path& output, int socket = -1) {
    std::vector<char*> argv;
    for (const auto& arg : command) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, output.c_str(), O_CREAT | O_TRUNC | O_WRONLY, 0600);
    posix_spawn_file_actions_adddup2(&actions, STDOUT_FILENO, STDERR_FILENO);
    if (socket >= 0) posix_spawn_file_actions_adddup2(&actions, socket, 3);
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

// One vke-runner with its request, crash record and result.
class Worker {
public:
    Worker(const fs::path& project, json request, int socket = -1)
        : root_(fs::absolute(project).lexically_normal()) {
        std::string pattern = (fs::temp_directory_path() / "vke-run-XXXXXX").string();
        if (!::mkdtemp(pattern.data())) throw std::runtime_error("Cannot create worker directory");
        work_.dir = pattern;
        work_.record = map(work_.dir / "record", true);
        if (!work_.record) throw std::runtime_error("Cannot create worker crash record");
        request["project"] = root_.string();
        std::string error;
        if (!writeFileAtomic(work_.dir / "request.json", request.dump(), error)) throw std::runtime_error(error);
        const auto runner = fs::read_symlink("/proc/self/exe").parent_path() / "vke-runner";
        pid_ = start({runner.string(), work_.dir.string()}, work_.dir / "log", socket);
    }
    ~Worker() {
        if (pid_ > 0) waitFor(pid_, 0);
    }
    Worker(const Worker&) = delete;

    // Waits for the end, or stops the process when the time is up.
    json finish(double seconds) {
        const auto [status, expired] = waitFor(std::exchange(pid_, 0), seconds);
        std::string data;
        auto result = json::parse(readFile(work_.dir / "result.json", data) ? data : "", nullptr, false);
        if (expired || !WIFEXITED(status) || WEXITSTATUS(status) != 0 || !result.is_object())
            result = crash(work_, root_, status, expired);
        std::ifstream log(work_.dir / "log");
        std::array<char, 8192> head{};
        log.read(head.data(), head.size());
        if (log.gcount()) result["output"] = std::string(head.data(), size_t(log.gcount()));
        return result;
    }

private:
    fs::path root_;
    Scratch work_;
    pid_t pid_ = 0;
};

void checkTimeout(double seconds) {
    if (!(seconds > 0 && std::isfinite(seconds))) throw std::runtime_error("Timeout must be finite and positive");
}
} // namespace

json runGame(const fs::path& project, json request, double timeoutSeconds) try {
    checkTimeout(timeoutSeconds);
    return Worker(project, std::move(request)).finish(timeoutSeconds);
} catch (const std::exception& e) {
    return {{"ok", false}, {"error", e.what()}, {"exit", 1}};
}

json runPlayers(const fs::path& project, json request, double timeoutSeconds) try {
    using namespace std::chrono;
    using net::Frame;
    checkTimeout(timeoutSeconds);
    const int count = request.at("players");
    struct Player {
        int fd = -1;
        std::unique_ptr<Worker> worker;
        std::vector<net::Packet> packets;
        bool arrived = false, done = false, failed = false, stuck = false;
        ~Player() {
            if (fd >= 0) ::close(fd);
        }
    };
    std::deque<Player> players(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        int pair[2];
        if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair)) throw std::runtime_error("Cannot connect players");
        players[size_t(i)].fd = pair[0];
        request["player"] = i;
        struct Close {
            int fd;
            ~Close() { ::close(fd); }
        } theirs{pair[1]};
        players[size_t(i)].worker = std::make_unique<Worker>(project, request, pair[1]);
    }

    net::Wire wire(count, request.value("delay", 0.), request.value("loss", 0.), request.value("seed", 1u));
    // Starting a game takes a while. Afterwards nobody keeps the others
    // waiting for long, unless a script hangs.
    const auto end = steady_clock::now() + duration<double>(timeoutSeconds);
    auto patience = end;
    bool stopping = false, overrun = false;
    while (!stopping) {
        std::vector<pollfd> waiting;
        std::vector<Player*> owners;
        for (Player& p : players)
            if (!p.arrived) {
                waiting.push_back({p.fd, POLLIN, 0});
                owners.push_back(&p);
            }
        const auto left = duration_cast<milliseconds>(std::min(end, patience) - steady_clock::now()).count();
        if (left <= 0 || ::poll(waiting.data(), waiting.size(), int(left)) == 0) {
            overrun = end < patience;
            for (Player* p : owners) p->failed = p->stuck = !overrun;
            break;
        }
        for (size_t i = 0; i < waiting.size(); ++i) {
            if (!waiting[i].revents) continue;
            Player& p = *owners[i];
            Frame frame;
            // A closed connection is a crash, or an error before the first step.
            p.failed = !net::readFrame(p.fd, frame) || frame.kind == Frame::Failed;
            p.arrived = true;
            p.done = frame.kind == Frame::Done;
            stopping |= p.failed;
            p.packets = std::move(frame.packets);
        }
        if (stopping || !std::all_of(players.begin(), players.end(), [](const Player& p) { return p.arrived; })) continue;

        // In a fixed order, whoever was faster.
        for (Player& p : players)
            for (auto& packet : std::exchange(p.packets, {})) wire.send(std::move(packet));
        auto arrivals = wire.step();
        stopping = std::all_of(players.begin(), players.end(), [](const Player& p) { return p.done; });
        for (int i = 0; i < count; ++i) {
            Player& p = players[size_t(i)];
            net::writeFrame(p.fd, {stopping ? Frame::Done : Frame::Step, {}, std::move(arrivals[size_t(i)])});
            p.arrived = false;
        }
        patience = steady_clock::now() + seconds(5);
    }

    json result{{"ok", true}, {"players", json::array()}, {"pictures", json::array()}, {"diagnostics", json::array()}};
    auto fail = [&](const std::string& why, int exit) {
        result["ok"] = false;
        result["error"] = result.contains("error") ? result.at("error").get<std::string>() + "; " + why : why;
        result["exit"] = std::max(exit, result.value("exit", 0));
    };
    if (overrun) fail("The test did not end in time. Make it shorter or increase --timeout.", 3);
    for (Player& p : players)
        if (!p.failed) net::writeFrame(p.fd, {Frame::Failed, {}, {}});
    const bool finished = std::all_of(players.begin(), players.end(), [](const Player& p) { return p.done; });
    for (int i = 0; i < count; ++i) {
        Player& p = players[size_t(i)];
        json report = p.worker->finish(p.stuck ? 0 : 5);
        report["player"] = i;
        if (p.failed || (finished && !report.value("ok", false)))
            fail("Player " + std::to_string(i) + ": " + report.value("error", "ended early"), report.value("exit", 1));
        result["time"] = std::max(result.value("time", 0.), report.value("time", 0.));
        for (const char* list : {"pictures", "diagnostics"})
            for (json item : report.value(list, json::array())) {
                item["player"] = i;
                result[list].push_back(std::move(item));
            }
        result["players"].push_back(std::move(report));
    }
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
