#include "TaskStorage.hpp"
#include "vke/File.hpp"
#include "../serial/SceneJson.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <set>
#include <stdexcept>

namespace vke::tasks::detail {

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

Json failure(const std::string& message) {
    return {{"ok", false}, {"error", message}};
}

Json readJson(const Path& path, Json fallback) {
    if (!exists(path)) return fallback;
    std::string bytes;
    require(readFile(path, bytes), "Cannot read " + path.string());
    Json out = Json::parse(bytes, nullptr, false);
    require(out.is_object(), "Damaged metadata in " + path.string());
    return out;
}

void write(const Path& file, std::string_view bytes) {
    create_directories(file.parent_path());
    require(!is_symlink(file), "Refusing to overwrite link " + file.string());
    std::string message;
    if (!writeFileAtomic(file, bytes, message)) throw std::runtime_error(message);
}

void store(const Path& file, const Json& value) {
    write(file, value.dump());
}

// Build output, transient editor files and VCS metadata stay outside both
// snapshots and agent copies. Never follow links out of the project.
bool tracked(const Path& relative) {
    if (relative.empty() || relative.is_absolute() || relative.lexically_normal() != relative) return false;
    for (const auto& part : relative) {
        const auto& text = part.native();
        if (text.empty() || text.find('\0') != std::string::npos ||
            (text[0] == '.' && text != ".gitignore") || text == "build" || text.ends_with('~')) return false;
    }
    return true;
}

Path safePath(const Path& project, const Path& relative) {
    require(tracked(relative), "Not a project file: " + relative.string());
    Path file = project;
    for (const auto& part : relative) {
        file /= part;
        require(!is_symlink(file), "History cannot follow a link: " + file.string());
    }
    return file;
}

Path state(const Path& project) {
    require(is_directory(project), "Not a project directory: " + project.string());
    Path path = project / ".vke";
    require(!is_symlink(path), ".vke must be a project directory, not a link");
    return path;
}

// Derive the parent only from the actual layout. An edited task file can
// never nominate an arbitrary target directory for its merge.
Path mainProject(const Path& root) {
    const auto project = canonical(root);
    const auto work = project.parent_path();
    if (work.filename() == "work" && work.parent_path().filename() == ".vke")
        return work.parent_path().parent_path();
    return project;
}

std::string ticket() {
    using namespace std::chrono;
    static std::atomic_uint sequence{};
    return std::to_string(duration_cast<microseconds>(system_clock::now().time_since_epoch()).count())
        + "-" + std::to_string(::getpid()) + "-" + std::to_string(++sequence);
}

Guard::Guard(const Path& project) {
    const auto dir = state(project);
    create_directories(dir);
    fd = ::open(dir.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
    require(fd >= 0, "Cannot open " + dir.string());
    while (::flock(fd, LOCK_EX) != 0) {
        if (errno == EINTR) continue;
        ::close(fd);
        throw std::runtime_error("Cannot lock " + dir.string());
    }
}
Guard::~Guard() { ::close(fd); }

namespace {
constexpr uintmax_t maxBytes = 16u * 1024 * 1024;

// This is a cache key. Compare the bytes before reusing a blob and use a
// distinct name on collision.
std::string keyOf(std::string_view data) {
    uint64_t hash = 0xcbf29ce484222325ULL;
    for (unsigned char c : data) hash = (hash ^ c) * 0x100000001b3ULL;
    return scenejson::idText(hash);
}

std::string stampOf(const struct stat& info) {
    return std::to_string(info.st_ino) + ":" + std::to_string(info.st_ctim.tv_sec) +
        ":" + std::to_string(info.st_ctim.tv_nsec) + ":" + std::to_string(info.st_size);
}

Json readEntry(History& history, const Path& file, const Json& cached = nullptr) {
    struct stat info{};
    if (::lstat(file.c_str(), &info) != 0) {
        if (errno == ENOENT) return nullptr;
        throw std::runtime_error("Cannot inspect " + file.string());
    }
    require(S_ISREG(info.st_mode), "Expected a regular file: " + file.string());
    const auto stamp = stampOf(info);
    if (cached.is_object() && cached.value("stamp", "") == stamp) return cached;
    if (info.st_size > static_cast<off_t>(maxBytes))
        return Json{{"large", true}, {"stamp", stamp}, {"bytes", info.st_size}};

    std::string bytes;
    require(readFile(file, bytes), "Cannot read " + file.string());
    require(::lstat(file.c_str(), &info) == 0 && stamp == stampOf(info), "Changed while reading " + file.string());
    auto value = history.remember(bytes);
    value["stamp"] = stamp;
    return value;
}
} // namespace

History::History(const Path& project) : root(canonical(project)), dir(state(root) / "history"), guard(root) {
    require(!is_symlink(dir) && !is_symlink(dir / "blobs"), "History directories may not be links");
    require(is_regular_file(root / "project.json") || is_regular_file(dir / "index.json"),
            "No project.json in " + root.string());
    if (exists(dir / "inflight.json")) finish(readJson(dir / "inflight.json"));
    else index = readJson(dir / "index.json", {{"tasks", Json::array()}});
    require(index.contains("tasks") && index.at("tasks").is_array(), "Invalid history index");
}

Json History::remember(std::string_view bytes) {
    if (bytes.size() > maxBytes)
        return Json{{"large", true}, {"stamp", keyOf(bytes)}, {"bytes", bytes.size()}};
    const std::string base = keyOf(bytes);
    auto key = base;
    for (int n = 1;; ++n) {
        Path path = dir / "blobs" / key;
        if (!exists(path)) {
            write(path, bytes);
            break;
        }
        std::string previous;
        require(!is_symlink(path) && readFile(path, previous), "Cannot read history file " + key);
        if (previous == bytes) break;
        key = base + "-" + std::to_string(n);
    }
    return {{"key", key}};
}

std::string History::contents(const Json& entry) {
    const std::string key = entry.at("key");
    require(key.size() >= 16 && key.find_first_not_of("0123456789abcdef-") == std::string::npos,
            "Invalid history file name");
    std::string bytes;
    const auto path = dir / "blobs" / key;
    require(!is_symlink(path) && readFile(path, bytes) && keyOf(bytes) == key.substr(0, 16),
            "Missing or damaged history file " + key);
    return bytes;
}

Json History::entry(const Path& relative) {
    return readEntry(*this, safePath(root, relative));
}

Json History::snapshot(const Path& project, const Json& cache) {
    Json result = Json::object();
    for (recursive_directory_iterator it(project), end; it != end; ++it) {
        const auto rel = it->path().lexically_relative(project);
        if (!tracked(rel) || it->is_symlink()) {
            it.disable_recursion_pending();
            continue;
        }
        if (it->is_directory()) {
            if (exists(it->path() / "project.json")) it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file()) continue;
        const auto file = rel.generic_string();
        auto value = readEntry(*this, it->path(), current(cache, file));
        if (!value.is_null()) result[file] = std::move(value);
    }
    return result;
}

void History::materialize(const Path& destination, const Json& snapshot) {
    require(!is_symlink(destination.parent_path()) && !exists(destination) && !is_symlink(destination),
            "Copy already exists or is a link: " + destination.string());
    for (const char* folder : {"scenes", "scripts", "assets", "tests", "prefabs"})
        create_directories(destination / folder);
    for (const auto& [relative, entry] : snapshot.items()) {
        const Path target = safePath(destination, relative);
        if (!entry.contains("large")) write(target, contents(entry));
        else {
            create_directories(target.parent_path());
            copy_file(safePath(root, relative), target);
            // Match mtime so an untouched, non-restorable asset in a copy
            // can be distinguished from an edit to one.
            last_write_time(target, last_write_time(root / relative));
        }
    }
}

void History::save() { store(dir / "index.json", index); }

void History::publish(const Json& changes) {
    Json journal{{"index", index}, {"changes", changes}};
    store(dir / "inflight.json", journal);
    finish(journal);
}

void History::finish(const Json& journal) {
    // All-or-nothing conflict checks. Replay after a process interruption is
    // idempotent and stops rather than replacing an intervening user edit.
    const auto& changes = journal.at("changes");
    index = journal.at("index");
    for (const auto& change : changes) {
        const auto relative = change.at("file").get<std::string>();
        const auto observed = entry(relative);
        require(matches(observed, change.at("before")) || matches(observed, change.at("after")),
                "Concurrent edit during transaction: " + relative + ". Inspect " + (dir / "inflight.json").string());
        if (!change.at("after").is_null()) contents(change.at("after"));
    }
    for (bool deleting : {false, true}) {
        for (const auto& change : changes) {
            const auto& after = change.at("after");
            if (after.is_null() != deleting) continue;
            const auto relative = change.at("file").get<std::string>();
            const auto observed = entry(relative);
            if (matches(observed, after)) continue;
            require(matches(observed, change.at("before")), "Changed during transaction: " + relative);
            const auto file = safePath(root, relative);
            if (deleting) remove(file);
            else write(file, contents(after));
        }
    }
    save();
    remove(dir / "inflight.json");
}

bool matches(const Json& a, const Json& b) {
    if (a.is_null() || b.is_null()) return a == b;
    if (a.contains("large") || b.contains("large")) return a == b;
    return a.at("key") == b.at("key");
}

Json current(const Json& files, const std::string& file) {
    return files.contains(file) ? files.at(file) : Json(nullptr);
}

void update(Json& files, const std::string& file, const Json& value) {
    if (value.is_null()) files.erase(file);
    else files[file] = value;
}

Json between(const Json& before, const Json& after) {
    std::set<std::string> paths;
    for (auto files : {&before, &after})
        for (auto it = files->begin(); it != files->end(); ++it) paths.insert(it.key());
    auto changes = Json::array();
    for (const auto& file : paths) {
        Json a = current(before, file), b = current(after, file);
        if (!matches(a, b)) changes.push_back({{"file", file}, {"before", a}, {"after", b}});
    }
    return changes;
}
} // namespace vke::tasks::detail
