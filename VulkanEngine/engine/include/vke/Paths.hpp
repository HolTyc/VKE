#pragma once

#include <string>

namespace vke {
// Resolves a path relative to the engine's asset directory: the one of this
// build unless setAssetDir() chose another.
std::string assetPath(const std::string& relative);
void setAssetDir(const std::string& dir);

// Folders on the computer the engine was built on.
struct BuildPaths {
    const char* assets;
    const char* engineInclude; // for compiling scripts
    const char* glmInclude;    // ':'-separated
};
const BuildPaths& buildPaths();

} // namespace vke
