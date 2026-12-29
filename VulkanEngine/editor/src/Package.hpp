#pragma once

#include <filesystem>
#include <string>
#include <vector>

struct PackageResult {
    bool ok = false;
    std::filesystem::path folder, archive;
    std::string compilerOutput;        // when the scripts do not compile
    std::vector<std::string> messages; // the error, or warnings
};

// Turns a saved project into a game that runs without the editor: a folder
// with the player, compiled scripts and assets, and a .tar.gz of it. Contains
// no script sources. Safe to call on another thread.
PackageResult packageProject(const std::filesystem::path& project, const std::filesystem::path& destination);
