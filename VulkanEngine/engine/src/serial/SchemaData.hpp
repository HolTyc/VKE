#pragma once

#include <nlohmann/json.hpp>

namespace vke {
class Entity;
namespace scenejson {

using nlohmann::json;

// File fields and editor snapshots share the same conversion. File output
// can leave out optional defaults, while a snapshot includes every value.
json entityData(const Entity& entity, bool compact = true);
void readEntity(const json& document, Entity& entity);
void fieldWarnings(const json& document, std::vector<std::string>& warnings);
void readInstanceExtras(const json& document, Entity& entity);
json instanceExtras(const Entity& entity);

} // namespace scenejson
} // namespace vke
