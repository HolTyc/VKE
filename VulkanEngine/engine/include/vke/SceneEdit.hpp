#pragma once

#include <nlohmann/json.hpp>

#include <filesystem>

namespace vke {

// An empty scene path selects the main scene. With null selectors, return a
// short outline. [] reads every entity in full, ["Player", "0123..."] reads
// the matching entities. Ambiguous names must be replaced with ids.
nlohmann::json sceneQuery(const std::filesystem::path& project, const std::filesystem::path& scene,
                          const nlohmann::json& selectors = nullptr);

// Apply a list atomically. Each entry is {create: {...}}, or selects an
// entity (or entities: [...]) and supplies a merge patch, path + value,
// or delete: true. Returns {ok, entities: [changed ids], diagnostics: [...]}.
nlohmann::json sceneEdit(const std::filesystem::path& project, const std::filesystem::path& scene,
                         const nlohmann::json& changes, const nlohmann::json& scripts = nullptr,
                         const nlohmann::json& lockedIds = nullptr);

} // namespace vke
