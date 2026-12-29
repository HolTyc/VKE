#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace vke {

// Replaces a file in one step: readers and crashes see either the old content
// or the new one, never a half-written file. Links are followed, permissions
// kept, and a read-only file is refused.
bool writeFileAtomic(const std::filesystem::path& path, std::string_view data, std::string& error);

bool readFile(const std::filesystem::path& path, std::string& data);

} // namespace vke
