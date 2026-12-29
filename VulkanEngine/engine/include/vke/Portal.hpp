#pragma once

#include "Entity.hpp"

#include <glm/glm.hpp>

namespace vke {

class Scene;

// Helpers around PortalComponent. A portal lies in its entity's local XY plane,
// faces along +Z and is taller along Y. Put it a hair in front of a wall.

// The portal on the other side, or null when either one is closed or missing.
Entity* portalExit(Scene& scene, const Entity& portal);

// Takes anything in front of `entry` to the matching place at `exit`: walking
// into one portal means walking out of the other.
glm::mat4 portalPassage(const Entity& entry, const Entity& exit);

// The open portal that a straight line enters from its front, or null.
Entity* portalBetween(Scene& scene, const glm::vec3& from, const glm::vec3& to);

} // namespace vke
