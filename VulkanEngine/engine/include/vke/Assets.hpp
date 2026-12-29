#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace vke {

enum class AssetKind { Other, Image, Model, Audio, Prefab, Scene, Script };
AssetKind assetKind(const std::filesystem::path& path); // by extension

// Scenes and prefabs refer to other files by their path inside the project.
// These functions keep the references working when files move, and find the
// ones that no longer do. `from` and `to` may be files or folders.

// The document with every reference updated; the same text when it has none.
std::string renameReferences(const std::string& document, const std::filesystem::path& from,
                             const std::filesystem::path& to);

// Updates every scene and prefab of a project, plus project.json. Returns the
// changed files. `problems` receives files that could not be written and
// script sources that mention the old path, which are never edited.
std::vector<std::filesystem::path> renameProjectReferences(const std::filesystem::path& project,
                                                           const std::filesystem::path& from,
                                                           const std::filesystem::path& to,
                                                           std::vector<std::string>& problems);

// Scenes and prefabs that use a file, or anything inside a folder.
std::vector<std::filesystem::path> filesUsing(const std::filesystem::path& project,
                                              const std::filesystem::path& asset);

struct MissingAsset {
    std::filesystem::path file; // the scene or prefab
    std::string path;           // what it refers to
};
std::vector<MissingAsset> missingAssets(const std::filesystem::path& project,
                                        const std::function<bool(const std::string&)>& exists);

// Every file of one kind, as sorted project-relative paths.
std::vector<std::string> listAssets(const std::filesystem::path& project, AssetKind kind);

} // namespace vke
