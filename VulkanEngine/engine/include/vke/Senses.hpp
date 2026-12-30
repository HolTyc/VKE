#pragma once

// Questions about the space in a scene, with numbers as answers. For agents,
// who cannot see depth in a picture. The CLI, MCP server and tools share this.
#include <nlohmann/json.hpp>

namespace vke {

class Scene;

// {"ask": "distance", "entities": [A, B]}
// {"ask": "size", "entity": A}
// {"ask": "below", "entity": A or [x, y, z]}
// {"ask": "visible", "entity": A or [x, y, z]}   without one, from the camera
// {"ask": "level", "player": A, "speed": 5, "jump": 1.2, "gravity": 9.81}   all optional
//
// Entities are given by name or id, and include what is below them in the
// hierarchy. "level" looks for mistakes: things that float or overlap, and
// places the player cannot reach. It returns them as "diagnostics".
// Throws std::runtime_error for questions that have no answer.
nlohmann::json ask(Scene& scene, const nlohmann::json& question);

} // namespace vke
