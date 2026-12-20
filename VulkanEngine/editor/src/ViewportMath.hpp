#pragma once

#include <vke/Components.hpp>
#include <algorithm>
#include <cmath>

namespace view {
using namespace glm;

// Test in sprite-local coordinates so rotated and mirrored quads remain pickable.
inline bool hitSprite(vec2 point, const vke::Transform& t) {
    vec2 delta = point - vec2(t.position);
    float a = radians(t.rotation.z);
    const vec2 x{std::cos(a), std::sin(a)};
    const vec2 y{-x.y, x.x};
    return std::abs(dot(delta, x)) <= std::abs(t.scale.x) * .5f &&
           std::abs(dot(delta, y)) <= std::abs(t.scale.y) * .5f;
}

// Direction is transformed without normalization. t stays comparable between
// meshes with different scales. Planes have zero thickness along one axis.
inline float intersectBox(vec3 origin, vec3 direction, vec3 lo, vec3 hi, float limit) {
    float near = 0, far = limit;
    for (int i = 0; i < 3; ++i) {
        if (std::abs(direction[i]) < 1e-8f) {
            if (origin[i] < lo[i] || origin[i] > hi[i]) return limit;
            continue;
        }
        float a = (lo[i] - origin[i]) / direction[i], b = (hi[i] - origin[i]) / direction[i];
        near = std::max(near, std::min(a, b));
        far = std::min(far, std::max(a, b));
        if (near > far) return limit;
    }
    return near;
}

inline float intersectSphere(vec3 o, vec3 d, float limit) {
    float a = dot(d, d), b = dot(o, d), c = dot(o, o) - .25f;
    float disc = b * b - a * c;
    if (disc < 0 || a == 0) return limit;
    float t = (-b - std::sqrt(disc)) / a;
    return t >= 0 ? std::min(limit, t) : limit;
}

inline float gridStep(float unitsPerPixel) {
    return std::exp2(std::ceil(std::log2(40 * unitsPerPixel)));
}
} // namespace view
