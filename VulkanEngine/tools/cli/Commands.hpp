#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace tools {
namespace fs = std::filesystem;
using nlohmann::json;

struct Usage : std::runtime_error { using std::runtime_error::runtime_error; };
json invoke(const std::vector<std::string>& args, fs::path directory);
int serve(const fs::path& directory);
json build(const fs::path& root, bool validate, double timeout, bool withTests = false);
json test(const fs::path& root, const std::string& name, json options, double timeout);
std::string plain(const json& result);
} // namespace tools
