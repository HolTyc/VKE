#pragma once

// Scene <-> JSON. Mesh references round-trip through Mesh::source
// ("primitive:cube" / "model:<path>"); script slots serialize their type and
// property values only — instances are recreated afterwards by ScriptHost.
//
// A .prefab file has the same format as a scene, with one top-level entity.
// Scenes store an instance as the prefab's path plus explicit overrides. A
// prefab may hold instances of others; an instance of it has all their entities.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace vke {

class Entity;
class Scene;
class Renderer3D;
struct PrefabSource;
struct ScriptSlot;
struct SceneAssetHooks;

// One difference between a prefab instance and its file.
struct PrefabOverride {
    uint64_t source = 0;    // entity id inside the prefab
    std::string entity;     // its name
    std::string field;      // JSON pointer such as "/transform/scale"; empty = entity removed
    bool placement = false; // position and rotation of the root belong to the instance
};

class SceneSerializer {
public:
    SceneSerializer(Scene& scene, Renderer3D& renderer);
    // Reads and writes scenes without loading any asset, for tools and tests.
    // Prefab paths are relative to `root`.
    SceneSerializer(Scene& scene, std::filesystem::path root)
        : scene_(scene), root_(std::move(root)) {}

    // An entity that is never written, such as the editor's own camera.
    uint32_t skipEntity = 0;
    // Adds properties a prefab file does not mention yet, so that new script
    // members do not look like changes made to the instance.
    std::function<void(ScriptSlot&)> completeScript;

    // Callers with live script instances must ScriptHost::captureProps first.
    std::string serialize() const;

    // Replaces the scene (waitIdle + clear) with the JSON's contents, or
    // changes nothing and returns false. Script slots come back without
    // instances — call ScriptHost::instantiate after.
    bool deserialize(const std::string& json, std::string& error);

    // Saving is atomic: a crash or full disk leaves the previous file intact.
    bool saveToFile(const std::filesystem::path& path, std::string& error) const;
    bool loadFromFile(const std::filesystem::path& path, std::string& error);

    // Assets that could not be loaded and other repairs made by the last
    // deserialize or paste. The scene keeps the original references.
    const std::vector<std::string>& warnings() const { return warnings_; }

    // ---- copies --------------------------------------------------------------
    // The entities and everything below them.
    std::string copy(const std::vector<uint32_t>& ids) const;
    // Adds copied entities with new ids and returns the top-level ones.
    // References and parents inside the copy point to the new entities, other
    // ones stay as they are. `keepIds` is for the same entities on another
    // computer.
    std::vector<uint32_t> paste(const std::string& json, std::string& error, bool keepIds = false);

    // ---- prefabs -------------------------------------------------------------
    // Paths are relative to the project (Renderer3D::setAssetRoot).
    uint32_t instantiate(const std::string& prefabPath, std::string& error); // 0 on failure

    // Writes `root` and everything below it to a prefab file. Returns the
    // scene's JSON with an instance in its place, or "" on failure.
    std::string createPrefab(const Entity& root, const std::string& prefabPath,
                             std::string& error);
    std::vector<PrefabOverride> overrides(const Entity& instance) const;
    // The scene's JSON without this override.
    std::string revert(const Entity& instance, const PrefabOverride& change) const;
    // Writes the instance's overrides, and entities added below it, to the
    // prefab file. Returns the scene's JSON, which updates every instance when
    // it is deserialized, or "" on failure.
    std::string apply(const Entity& instance, std::string& error);
    // Turns the instance into ordinary entities.
    void unpack(const Entity& instance);

private:
    std::filesystem::path resolve(const std::string& path) const;
    std::filesystem::path destination(const std::string& path) const;
    std::shared_ptr<const PrefabSource> loadPrefab(const std::string& path, std::string& error);
    std::string write(const std::vector<const Entity*>& entities, bool whole = false) const;
    std::vector<Entity*> build(const std::string& json, Scene& scene);

    Scene& scene_;
    const SceneAssetHooks* assets_ = nullptr;
    Renderer3D* renderer_ = nullptr;
    std::filesystem::path root_;
    std::vector<std::string> warnings_;
    std::unordered_map<std::string, std::shared_ptr<const PrefabSource>> prefabs_;
    std::vector<std::string> nesting_; // prefab files being read, outermost first
};

} // namespace vke
