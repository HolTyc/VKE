#pragma once

// Project collaboration. Only this library knows the on-disk history format.
// All paths passed by users are project relative, except the project root.
#include <nlohmann/json.hpp>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace vke::tasks {

using Path = std::filesystem::path;
using Json = nlohmann::json;

struct Merge {
    Json document;
    Json conflicts = Json::array(); // {id, path, reason, base, current, incoming}
};
// Three versions of a scene, prefab or project document. Fields changed in
// both versions keep the local value. Arrays of entities are matched by id.
Merge merge(const Json& base, const Json& local, const Json& incoming,
            const Json& lockedIds = Json::array());

// The following commands return {ok, ...} or {ok:false, error, ...}.
// For copied tasks, end() is run in the copy and validate checks the merged
// candidate (including edits made in the main project since the copy began).
using Validate = std::function<Json(const Path&)>;
Json begin(const Path& root, const std::string& title, bool copy = false);
Json end(const Path& root, const Validate& validate = {});
Json list(const Path& root);
Json undo(const Path& root, const std::string& id = {});

Json status(const Path& root);
Json locks(const Path& root, const Path& scene); // array of hex id strings
Json setLock(const Path& root, const Path& scene, const std::string& id, bool locked);
Json note(const Path& root, const Path& scene, const std::string& id, const std::string& text,
          const Json& position = nullptr);
Json removeNote(const Path& root, const std::string& noteId);

// Editor-only hooks. The first observation stores a baseline, later ones
// coalesce external edits. User saves advance only the written file's baseline.
Json observe(const Path& root);
Json save(const Path& root, const Path& scene, const std::string& expected, const std::string& content);
Json acknowledge(const Path& root, const std::vector<Path>& paths);

// A lease tied to the editor process makes a killed editor immediately appear
// offline. Selection and unsaved state are kept separate from persistent notes.
class Session {
public:
    Session() = default;
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    Json publish(const Path& root, const Json& state);
    void close();
private:
    int fd_ = -1;
    Path file_;
    std::string previous_;
};

} // namespace vke::tasks
