#pragma once

// JSON tools for editor projects. These headers are opt-in: game scripts and
// the runtime do not need nlohmann/json.
#include <nlohmann/json.hpp>

#include <string>

namespace vke {

class Entity;

// Component name -> {description, fields: {name: {type, default, ...}}}.
// Defaults come from the same C++ members used to create an entity.
const nlohmann::json& componentSchema();

// The same for what every entity has beside components: id, name, parent and
// active.
const nlohmann::json& entitySchema();

// A stable field order, short arrays on one line. Used wherever a scene or
// prefab is rewritten, including automated edits and reference updates.
std::string formatScene(const nlohmann::json& document);

// Snapshot an entity's editable fields. Apply only the component edits since
// that snapshot to another selected entity. Identity, hierarchy, Transform
// and script instances are managed separately by the editor.
nlohmann::json inspectEntity(const Entity& entity);
void copyInspectorFields(const Entity& active, const nlohmann::json& before, Entity& dest);

} // namespace vke
