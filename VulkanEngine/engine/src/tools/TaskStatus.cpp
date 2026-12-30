#include "TaskStorage.hpp"
#include "../serial/SceneJson.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>

namespace vke::tasks {
using namespace detail;

Json detail::activity(const Path& root) {
    auto info = readJson(state(mainProject(root)) / "directions.json",
                         {{"locks", Json::array()}, {"notes", Json::array()}});
    require(info.at("locks").is_array() && info.at("notes").is_array(), "Invalid project directions");
    return info;
}

Json detail::live(const Path& root) {
    const auto file = state(root) / "editor.lock";
    const int fd = ::open(file.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    // The lock, unlike a PID file, is released by the OS even on SIGKILL.
    if (fd < 0) return {{"open", false}};
    const bool running = ::flock(fd, LOCK_EX | LOCK_NB) < 0 && errno == EWOULDBLOCK;
    ::close(fd);
    if (!running) return {{"open", false}};
    auto session = readJson(state(root) / "editor.json");
    session["open"] = true;
    return session;
}

Session::~Session() { close(); }
void Session::close() {
    if (fd_ >= 0) ::close(fd_);
    fd_ = -1;
    file_.clear();
    previous_.clear();
}

Json Session::publish(const Path& root, const Json& data) {
    return command([&] {
        const auto dir = state(root);
        const auto file = dir / "editor.json";
        if (fd_ < 0 || file != file_) {
            close();
            create_directories(dir);
            fd_ = ::open((dir / "editor.lock").c_str(), O_RDONLY | O_CLOEXEC | O_CREAT | O_NOFOLLOW, 0600);
            if (fd_ < 0 || ::flock(fd_, LOCK_SH | LOCK_NB) < 0) {
                close();
                throw std::runtime_error("Cannot publish editor status at " + file.string());
            }
            file_ = file;
        }
        auto bytes = data.dump();
        if (bytes != previous_) {
            write(file, bytes);
            previous_ = std::move(bytes);
        }
        return Json{{"ok", true}};
    });
}

Json status(const Path& root) {
    return command([&] {
        Json info{{"scene", ""}, {"selection", Json::array()}, {"unsaved", false}, {"playing", false},
                  {"conflicts", Json::array()}, {"ok", true}};
        info.update(live(root));
        info.update(activity(root));
        return info;
    });
}

namespace {
std::string relativeScene(const Path& root, const Path& file) {
    auto name = file.lexically_normal();
    if (name.is_absolute()) name = name.lexically_relative(absolute(root).lexically_normal());
    require(tracked(name) && (name.extension() == ".scene" || name.extension() == ".prefab"),
            "Expected a scene or prefab inside the project");
    return name.generic_string();
}

std::string entityId(const std::string& id) {
    uint64_t value = scenejson::idFrom(id);
    require(value != 0, "Use a persistent hex entity id");
    return scenejson::idText(value);
}
} // namespace

Json locks(const Path& root, const Path& scene) {
    Json items = Json::array();
    const auto file = relativeScene(root, scene);
    const auto info = activity(root);
    for (const auto& lock : info.at("locks"))
        if (lock.at("scene") == file) items.push_back(lock.at("id"));
    return items;
}

Json setLock(const Path& root, const Path& scene, const std::string& id, bool locked) {
    return command([&] {
        const auto project = mainProject(root);
        Guard guard(project);
        auto info = activity(project);
        const Json target{{"scene", relativeScene(root, scene)}, {"id", entityId(id)}};
        auto& locks = info["locks"];
        auto it = std::find(locks.begin(), locks.end(), target);
        if (!locked && it != locks.end()) locks.erase(it);
        else if (locked && it == locks.end()) locks.push_back(target);
        store(state(project) / "directions.json", info);
        return Json{{"ok", true}, {"locked", locked}, {"target", target}};
    });
}

Json note(const Path& root, const Path& scene, const std::string& id, const std::string& text, const Json& position) {
    return command([&] {
        const auto project = mainProject(root);
        Guard guard(project);
        auto info = activity(project);
        require(text.find_first_not_of(" \t\n\r") != std::string::npos, "A note needs text");
        Json item{{"scene", relativeScene(root, scene)}, {"id", ticket()}, {"text", text}};
        if (!id.empty()) item["entity"] = entityId(id);
        if (!position.is_null()) {
            require(position.is_array() && position.size() == 3 &&
                    std::all_of(position.begin(), position.end(), [](const auto& n) {
                        return n.is_number() && std::isfinite(n.template get<double>());
                    }), "Expected a position with three numbers");
            item["position"] = position;
        }
        require(item.contains("entity") || item.contains("position"), "Pin a note to an entity or a position");
        info["notes"].push_back(item);
        store(state(project) / "directions.json", info);
        return Json{{"ok", true}, {"note", item}};
    });
}

Json removeNote(const Path& root, const std::string& noteId) {
    return command([&] {
        const auto project = mainProject(root);
        Guard guard(project);
        auto info = activity(project);
        auto& notes = info["notes"];
        auto it = std::find_if(notes.begin(), notes.end(), [&](const Json& item) { return item.at("id") == noteId; });
        require(it != notes.end(), "No such note: " + noteId);
        notes.erase(it);
        store(state(project) / "directions.json", info);
        return Json{{"ok", true}};
    });
}
} // namespace vke::tasks
