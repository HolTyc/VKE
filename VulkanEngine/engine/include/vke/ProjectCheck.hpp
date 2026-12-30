#pragma once

#include <nlohmann/json.hpp>

#include <filesystem>

namespace vke {

// An array of {severity,code,file,entity?,path,message,suggestion} records.
// Scripts use the same schema format as components. Pass {} for a project
// with no classes, or null to leave script lookup to the caller.
nlohmann::json checkProject(const std::filesystem::path& project, const nlohmann::json& scripts = nullptr);

// Check one document, including unsaved edits, in the context of project.json.
// File is relative to the project, with a .scene or .prefab extension.
nlohmann::json checkScene(const std::filesystem::path& project, const std::filesystem::path& file,
                          const nlohmann::json& document, const nlohmann::json& scripts = nullptr);

} // namespace vke
