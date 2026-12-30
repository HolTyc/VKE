#pragma once
#include <nlohmann/json_fwd.hpp>

namespace vke {
class ScriptHost;
struct ScriptSlot;
// Read defaults from a loaded, trusted registry.
nlohmann::json scriptSchema(const ScriptHost& host);
nlohmann::json scriptValues(const ScriptSlot& slot);
} // namespace vke
