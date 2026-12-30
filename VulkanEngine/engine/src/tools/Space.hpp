#pragma once

// What a scene looks like, as convex pieces: the drawn meshes, and colliders.

#include "../scene/Shapes.hpp"

#include <nlohmann/json.hpp>

#include <functional>
#include <string>
#include <vector>

namespace vke::space {

using nlohmann::json;
using shapes::Shape;

struct Piece {
    Shape shape;
    Entity* entity;
    bool drawn, solid; // solid: it has a collider that blocks. Triggers are left out.
};
// An entity with everything below it that a person would call one thing.
// Parents that only group others, without anything of their own, do not count.
struct Thing {
    Entity* entity;
    std::vector<int> pieces;
    Aabb box;
    bool drawn = false, solid = false;
    bool moves = false;   // by a script or as a body
    bool loose = false;   // a body that falls and is pushed
};

struct Space {
    explicit Space(Scene& scene);

    Scene& scene;
    std::vector<Piece> pieces;
    std::vector<Thing> things;
    std::vector<int> thingOf; // for each piece
    BoxTree tree;

    // The first piece on a line that is not left out.
    struct Look {
        int piece = -1;
        float distance = 0;
        glm::vec3 point{0};
    };
    Look look(const glm::vec3& from, const glm::vec3& direction, float distance,
              const std::function<bool(const Piece&)>& skip) const;
    int thing(const Entity& e) const; // -1 when it has no pieces
};

// Between the surfaces, negative when one is inside the other.
float gap(const Shape& a, const Shape& b);
bool inside(const Space& space, const Thing& thing, const glm::vec3& point);

json vector(const glm::vec3& v);
json identity(const Entity& e);
// By name or id. Throws when there is none, or several with the name.
Entity& select(Scene& scene, const json& selector);

json checkLevel(Scene& scene, const json& options);

} // namespace vke::space
