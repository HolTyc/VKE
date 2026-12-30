#pragma once

#include "Components.hpp"

#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

namespace vke {

class Entity;
class NavGrid;
class Scene;

// The size and abilities of whoever walks.
struct NavShape {
    float radius = 0.4f, height = 1.8f, stepHeight = 0.35f, maxSlope = 45.0f;
    bool operator==(const NavShape&) const = default;
};

struct NavPath {
    bool found = false;
    std::vector<glm::vec3> points; // corners on the ground, from start to goal
    float length = 0;
    std::string problem;           // why there is no path
    glm::vec3 nearest{0.0f};       // then the closest place that can be reached
    explicit operator bool() const { return found; }
};

// Finds ways through a 3D level, over everything the static colliders let
// someone of a given size walk on: slopes and steps, not jumps or drops. Works
// the ground out where a search needs it and starts again when a static
// collider has changed. Bodies are not part of the level, so doors and lifts
// that move do not block a path. The same questions get the same answers.
//
// GameRuntime moves the NavAgentComponents before every physics step.
class Navigation {
public:
    // Positions may be anywhere from the feet to the head.
    NavPath find(Scene& scene, const glm::vec3& from, const glm::vec3& to, const NavShape& shape = {});
    // The collider and CharacterComponent of an entity.
    static NavShape shapeOf(Scene& scene, Entity& entity);

    void update(Scene& scene, float dt);
    void reset() { grids_.clear(); }

private:
    NavGrid& grid(Scene& scene, const NavShape& shape);
    std::vector<std::shared_ptr<NavGrid>> grids_; // one for each shape
    uint64_t level_ = 0; // changes with the static colliders
    float sinceCheck_ = 0;
};

} // namespace vke
