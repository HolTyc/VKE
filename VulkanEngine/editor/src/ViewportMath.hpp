#pragma once

#include <vke/Components.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace view {
using namespace glm;

// Test in sprite-local coordinates so rotated, mirrored and sheared quads
// remain pickable. `model` is the sprite's flat world matrix.
inline bool hitSprite(vec2 point, const mat4& model) {
    const mat2 basis(model);
    if (determinant(basis) == 0) return false;
    const vec2 local = abs(inverse(basis) * (point - vec2(model[3])));
    return local.x <= .5f && local.y <= .5f;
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

// Two-sided, like the renderer. `indices` holds three entries per triangle.
inline float intersectTriangles(vec3 o, vec3 d, const std::vector<vec3>& points,
                                const std::vector<uint32_t>& indices, float limit) {
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const vec3 a = points[indices[i]];
        const vec3 u = points[indices[i + 1]] - a, v = points[indices[i + 2]] - a;
        const vec3 p = cross(d, v);
        const float det = dot(u, p);
        if (det == 0) continue; // parallel or degenerate
        const vec3 s = o - a, q = cross(s, u);
        const float x = dot(s, p) / det, y = dot(d, q) / det, t = dot(v, q) / det;
        if (x >= 0 && y >= 0 && x + y <= 1 && t >= 0 && t < limit) limit = t;
    }
    return limit;
}

inline float distanceToSegment(vec2 p, vec2 a, vec2 b) {
    const vec2 d = b - a;
    const float along = dot(d, d) > 0 ? clamp(dot(p - a, d) / dot(d, d), 0.f, 1.f) : 0.f;
    return length(p - a - d * along);
}

inline float snapped(float value, float step) {
    return step > 0 ? std::round(value / step) * step : value;
}

inline float gridStep(float unitsPerPixel) {
    return std::exp2(std::ceil(std::log2(40 * unitsPerPixel)));
}
} // namespace view
