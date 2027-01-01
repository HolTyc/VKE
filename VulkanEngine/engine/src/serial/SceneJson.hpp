#pragma once

// The parts of the scene format that work on plain JSON: ids, migration and
// the differences between a prefab and its instances. Nothing here touches
// the scene or the GPU.

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_map>

namespace vke::scenejson {

using nlohmann::json;

inline constexpr int kVersion = 2;

// Ids are written as 16 hex digits. As JSON numbers they would lose precision
// in tools that read every number as a double.
std::string idText(uint64_t id);
uint64_t idFrom(const json& value); // 0 when missing or malformed

// Brings any supported version up to date in place. Version 1 had no ids, so
// they are derived from each entity's position in the file and its name:
// loading the same file twice gives the same ids. Refuses newer formats.
bool migrate(json& root, std::string& error);

// The uuid an entity of a prefab gets inside one particular instance.
uint64_t memberId(uint64_t instance, uint64_t source);

// Rewrites "id", "parent" and every {"entity": id} reference listed in `map`.
using IdMap = std::unordered_map<uint64_t, uint64_t>;
IdMap instanceIds(const json& entities, uint64_t root, uint64_t instance);
void remapIds(json& value, const IdMap& map);
// Visits every {"entity": id} reference; `visit` may change the id.
void forEachReference(json& value, const std::function<void(uint64_t&)>& visit);

// The smallest patch that turns `base` into `current` (JSON merge patch, null
// removes). Script lists are compared slot by slot while their types match.
json diffEntity(const json& base, const json& current);
// Optionally report invalid script keys while checking a document.
void patchEntity(json& entity, const json& patch, const std::function<void(const std::string&)>& invalid = {});

// Calls visit for each asset path a scene or prefab document refers to and
// stores the returned value. Handles the "model:" prefix of mesh sources.
void forEachAssetPath(json& root, const std::function<std::string(const std::string&)>& visit);

// Reject traversal and symlinks to files outside the project on editor and
// command writes, including prefab destinations.
bool insideProject(const std::filesystem::path& project, const std::filesystem::path& relative);

} // namespace vke::scenejson
