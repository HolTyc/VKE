#pragma once

#include <filesystem>
#include <nlohmann/json_fwd.hpp>

namespace vke {

// Compares each original in art/source/ to the corresponding file in assets/.
// Never alters either tree. No graphics device is needed.
nlohmann::json checkArt(const std::filesystem::path& project);

} // namespace vke
