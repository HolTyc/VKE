#pragma once

#include <glm/glm.hpp>

#include <vector>

namespace vke {

class Scene;

// Triangles that cover what a light at `from` leaves dark in a 2D scene: all
// that lies behind solid tiles and behind sprites that cast shadows. The third
// coordinate of a corner is 1 for a place and 0 for a direction, in which the
// shadow goes on without an end.
//
// Light passes through a thing and stops where it comes out at the back, so
// that hedges and walls are lit themselves. A light inside a tile or sprite
// shines out of it.
std::vector<glm::vec3> spriteShadows(Scene& scene, const glm::vec2& from, float range);

} // namespace vke
