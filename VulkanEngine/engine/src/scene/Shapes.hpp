#pragma once

// Convex shapes and the tests between them, shared by Physics, Navigation and
// the level senses. Level meshes are taken apart into triangles.

#include "CollisionMesh.hpp"
#include "vke/Scene.hpp"
#include "vke/Tilemap.hpp"

#include <algorithm>
#include <cmath>

namespace vke::shapes {

// Resting colliders overlap by a hair, between `rest` and `slop`. A pair that
// overlaps no more than that on some axis counts as touching there, not as
// inside each other. Without the tolerance, a box sliding over a row of tiles
// would catch on the side of the next tile.
inline constexpr float slop = .005f, rest = .0025f, touchDistance = .01f;
inline constexpr float still = 1e-4f; // slower than this is not approaching
inline constexpr float infinite = std::numeric_limits<float>::infinity();

struct Shape {
    enum class Kind { Box, Round, Cylinder, Triangle } kind = Kind::Box;
    glm::vec3 center{0};
    glm::vec3 half{0};  // box
    glm::mat3 axes{1};
    glm::vec3 spine{0}; // round: a ball that fills everything from center - spine to center + spine
    float radius = 0;
    glm::vec3 corner[3]{}, normal{0}; // triangle, relative to the center

    float extent(const glm::vec3& n) const { // how far it reaches from its center in a direction
        if (kind == Kind::Cylinder)
            return std::abs(glm::dot(spine, n)) + radius * glm::length(glm::cross(axes[1], n));
        if (kind == Kind::Round) return std::abs(glm::dot(spine, n)) + radius;
        if (kind == Kind::Triangle)
            return std::max({glm::dot(corner[0], n), glm::dot(corner[1], n), glm::dot(corner[2], n)});
        float sum = 0;
        for (int i = 0; i < 3; ++i) sum += half[i] * std::abs(glm::dot(axes[i], n));
        return sum;
    }
    Aabb bounds() const {
        return {center - glm::vec3(extent({-1, 0, 0}), extent({0, -1, 0}), extent({0, 0, -1})),
                center + glm::vec3(extent({1, 0, 0}), extent({0, 1, 0}), extent({0, 0, 1}))};
    }
};

struct Separation {
    float distance; // negative = overlap
    glm::vec3 normal;
};
// The normal points from b to a. Two triangles are never compared.
Separation separation(const Shape& a, const Shape& b, bool flat = false);

struct Hit {
    bool found = false;
    float time = 0; // until they touch
    glm::vec3 normal{0};
};
// When does `a`, moving with `velocity` relative to `b`, touch it within `dt`?
Hit sweep(const Shape& a, const Shape& b, const glm::vec3& velocity, float dt, bool flat = false);

// Where a ray of unit direction enters the shape. From inside, the shape is
// not in the way.
bool raycast(const Shape& s, const glm::vec3& origin, const glm::vec3& direction, bool flat, float& distance,
             glm::vec3& normal);

// Without its lowest part. A ball becomes a smaller one.
Shape raised(Shape s, const glm::vec3& up, float amount);

// A collider in the world. With a mesh, the shape is only a box around it.
struct Placed {
    Entity& entity;
    const ColliderComponent& collider;
    Shape shape;
    const CollisionMesh* mesh = nullptr;
    glm::mat4 world{1};
};
Placed place(Scene& scene, Entity& entity, ColliderComponent& collider);
Shape boxAround(const glm::mat4& world, const glm::vec3& lo, const glm::vec3& hi);
Shape triangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c);

template <class Visit>
void forEachCollider(Scene& scene, Visit visit) {
    scene.forEach<ColliderComponent>([&](Entity& entity, ColliderComponent& c) {
        const Placed placed = place(scene, entity, c);
        if (c.shape != ColliderComponent::Shape::Mesh || placed.mesh) visit(placed);
    });
    if (!scene.is2D) return;
    scene.forEach<TilemapComponent>([&](Entity& entity, TilemapComponent& map) {
        forEachTileRun(map, [&](const Tile& tile, glm::vec2 center, glm::vec2 size) {
            if (!tile.solid) return;
            ColliderComponent box;
            box.offset = {center, 0};
            box.size = {size, 1};
            // Whoever keeps the collider gets the material, not the temporary box.
            static const ColliderComponent material;
            visit(Placed{entity, material, place(scene, entity, box).shape});
        });
    });
}

// The triangles of a mesh that reach into a box, both in world space.
template <class Visit>
void forEachTriangle(const CollisionMesh& mesh, const glm::mat4& world, const Aabb& box, Visit visit) {
    if (glm::determinant(glm::mat3(world)) == 0) return;
    mesh.tree().overlapping(box.transformed(glm::inverse(world)), [&](int i) {
        glm::vec3 p[3];
        for (int k = 0; k < 3; ++k) p[k] = world * glm::vec4(mesh.corner(i, k), 1);
        const Shape s = triangle(p[0], p[1], p[2]);
        if (s.normal != glm::vec3(0) && s.bounds().overlaps(box)) visit(s);
    });
}

} // namespace vke::shapes
