#include "Shapes.hpp"

#include "vke/Trace.hpp"

namespace vke::shapes {
namespace {
using Kind = Shape::Kind;

// Calls visit(axis) for each direction that can separate a box from a box or
// a triangle.
template <typename Visit>
void forEachAxis(const Shape& a, const Shape& b, bool flat, Visit&& visit) {
    auto faces = [&](const Shape& s) {
        if (s.kind == Kind::Triangle) visit(s.normal);
        else for (int i = 0; i < (flat ? 2 : 3); ++i) visit(s.axes[i]);
    };
    auto edge = [](const Shape& s, int i) {
        return s.kind == Kind::Triangle ? s.corner[(i + 1) % 3] - s.corner[i] : s.axes[i];
    };
    faces(b);
    if (a.kind == b.kind && a.axes == b.axes) return;
    faces(a);
    if (flat) return;
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) {
            const glm::vec3 n = glm::cross(edge(a, i), edge(b, k));
            if (const float length = glm::length(n); length > 1e-3f) visit(n / length);
        }
}

// The distance along n between a in front and b behind, and with their places
// exchanged. n is turned to the side with the larger one.
std::pair<float, float> apart(const Shape& a, const Shape& b, const glm::vec3& d, glm::vec3& n) {
    const float along = glm::dot(d, n);
    const float ahead = along - a.extent(-n) - b.extent(n), behind = -along - a.extent(n) - b.extent(-n);
    if (ahead >= behind) return {ahead, behind};
    n = -n;
    return {behind, ahead};
}

// Where between -1 and 1 the line c + t * s comes closest to a box.
float nearestToBox(const glm::vec3& c, const glm::vec3& s, const glm::vec3& half) {
    // Half the slope of the squared distance: rising, and straight between the
    // places where the line crosses a side.
    auto slope = [&](float t) {
        const glm::vec3 p = c + s * t;
        return glm::dot(s, p - glm::clamp(p, -half, half));
    };
    float lo = -1, hi = 1;
    if (slope(lo) >= 0) return lo;
    if (slope(hi) <= 0) return hi;
    for (int i = 0; i < 3; ++i)
        for (const float side : {-half[i], half[i]}) {
            if (s[i] == 0) continue;
            const float t = (side - c[i]) / s[i];
            if (t <= lo || t >= hi) continue;
            (slope(t) < 0 ? lo : hi) = t;
        }
    const float a = slope(lo), b = slope(hi);
    return lo + (hi - lo) * -a / (b - a);
}

// The shortest way from the segment c2 ± s2 to the segment c1 ± s1.
glm::vec3 between(const glm::vec3& c1, const glm::vec3& s1, const glm::vec3& c2, const glm::vec3& s2) {
    const glm::vec3 r = c1 - c2;
    const float a = glm::dot(s1, s1), e = glm::dot(s2, s2), b = glm::dot(s1, s2), c = glm::dot(s1, r), f = glm::dot(s2, r);
    float s = 0, t = 0;
    auto unit = [](float x) { return std::clamp(x, -1.f, 1.f); };
    if (a > 1e-12f) {
        const float denominator = a * e - b * b;
        if (denominator > 1e-6f * a * e) s = unit((b * f - c * e) / denominator);
        if (e > 1e-12f) t = unit((b * s + f) / e);
        s = unit((b * t - c) / a);
    }
    if (e > 1e-12f) t = unit((b * s + f) / e);
    return r + s1 * s - s2 * t;
}

glm::vec3 nearestOnTriangle(const glm::vec3& p, const Shape& s) {
    const glm::vec3 &a = s.corner[0], &b = s.corner[1], &c = s.corner[2];
    const glm::vec3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
    if (d1 <= 0 && d2 <= 0) return a;
    const glm::vec3 bp = p - b;
    const float d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
    if (d3 >= 0 && d4 <= d3) return b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const glm::vec3 cp = p - c;
    const float d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
    if (d6 >= 0 && d5 <= d6) return c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && d4 >= d3 && d5 >= d6) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    return p - s.normal * glm::dot(ap, s.normal); // above the inside
}

Separation triangleSeparation(const Shape& round, const Shape& t) {
    const glm::vec3 d = round.center - t.center;
    const float high = glm::dot(d + round.spine, t.normal), low = glm::dot(d - round.spine, t.normal);
    if (high * low < 0) {
        const glm::vec3 p = d + round.spine * ((high + low) / (low - high)); // where the spine meets the plane
        if (glm::length(nearestOnTriangle(p, t) - p) < 1e-4f) { // it goes right through: leave on the longer side
            const bool up = std::abs(high) > std::abs(low);
            return {-std::min(std::abs(high), std::abs(low)) - round.radius, up == (high > 0) ? t.normal : -t.normal};
        }
    }
    glm::vec3 best(infinite);
    float length = infinite;
    auto consider = [&](const glm::vec3& way) {
        if (const float l = glm::dot(way, way); l < length) best = way, length = l;
    };
    consider(d + round.spine - nearestOnTriangle(d + round.spine, t));
    if (round.spine != glm::vec3(0)) {
        consider(d - round.spine - nearestOnTriangle(d - round.spine, t));
        for (int i = 0; i < 3; ++i) {
            const glm::vec3 &a = t.corner[i], &b = t.corner[(i + 1) % 3];
            consider(between(d, round.spine, (a + b) * .5f, (b - a) * .5f));
        }
    }
    length = std::sqrt(length);
    return {length - round.radius, length > 1e-6f ? best / length : t.normal};
}

Separation roundSeparation(const Shape& round, const Shape& other, bool flat) {
    if (other.kind == Kind::Triangle) return triangleSeparation(round, other);
    glm::vec3 d = round.center - other.center;
    if (flat) d.z = 0;
    if (other.kind == Kind::Round) {
        if (round.spine != glm::vec3(0) || other.spine != glm::vec3(0))
            d = between(d, round.spine, glm::vec3(0), other.spine);
        const float length = glm::length(d);
        return {length - round.radius - other.radius, length > 1e-6f ? d / length : glm::vec3(0, 1, 0)};
    }
    const glm::mat3 toLocal = glm::transpose(other.axes);
    glm::vec3 local = toLocal * d, spine = toLocal * round.spine;
    if (flat) local.z = spine.z = 0;
    const glm::vec3 middle = local;
    if (spine != glm::vec3(0)) local += spine * nearestToBox(local, spine, other.half);
    const glm::vec3 outside = local - glm::clamp(local, -other.half, other.half);
    if (const float length = glm::length(outside); length > 1e-6f)
        return {length - round.radius, other.axes * (outside / length)};
    // The spine is inside: leave through the nearest side.
    auto depth = [&](int i) { return other.half[i] + std::abs(spine[i]) - std::abs(middle[i]); };
    int nearest = 0;
    for (int i = 1; i < (flat ? 2 : 3); ++i)
        if (depth(i) < depth(nearest)) nearest = i;
    return {-depth(nearest) - round.radius, other.axes[nearest] * (middle[nearest] < 0 ? -1.f : 1.f)};
}

// Closest point in a solid, in coordinates relative to its center.
glm::vec3 closest(const Shape& s, glm::vec3 p) {
    if (s.kind == Kind::Triangle) return nearestOnTriangle(p, s);
    if (s.kind == Kind::Box) return s.axes * glm::clamp(glm::transpose(s.axes) * p, -s.half, s.half);
    const auto along = s.spine * glm::clamp(glm::dot(p, s.spine) /
                                          std::max(glm::dot(s.spine, s.spine), 1e-12f), -1.f, 1.f);
    auto radial = p - along;
    if (s.kind == Kind::Cylinder) radial = p - s.axes[1] * glm::dot(p, s.axes[1]);
    const float r = glm::length(radial);
    return along + (r > s.radius ? radial * (s.radius / r) : radial);
}

// A cylinder has a continuum of side normals. Test the faces, axes and
// nearest features, then refine curved rim contacts by projecting between
// the two solids. Every candidate uses the exact support of the circular rim.
Separation cylinderSeparation(const Shape& a, const Shape& b) {
    const auto d = a.center - b.center;
    Separation best{-infinite, {0, 1, 0}};
    auto test = [&](glm::vec3 n) {
        const float length = glm::length(n);
        if (length < 1e-7f) return;
        n /= length;
        const float gap = apart(a, b, d, n).first;
        if (gap > best.distance + 1e-6f) best = {gap, n};
    };
    test(a.axes[1]);
    auto vertex = [&](glm::vec3 p) {
        test(p - closest(a, p));
        test(p - a.axes[1] * glm::dot(p, a.axes[1]));
    };
    if (b.kind == Kind::Round || b.kind == Kind::Cylinder) {
        if (b.kind == Kind::Cylinder) test(b.axes[1]);
        test(glm::cross(a.spine, b.spine));
        test(between(d, a.spine, glm::vec3(0), b.spine));
        vertex(-d + b.spine);
        vertex(-d - b.spine);
    } else {
        forEachAxis(a, b, false, test);
        if (b.kind == Kind::Triangle) {
            for (auto p : b.corner) vertex(p - d);
        } else {
            for (int i = 0; i < 8; ++i)
                vertex(b.axes * (b.half * glm::vec3(i&1 ? 1 : -1, i&2 ? 1 : -1, i&4 ? 1 : -1)) - d);
        }
    }
    glm::vec3 p = closest(a, -d);
    for (int i = 0; i < 16; ++i) {
        const auto q = closest(b, p + d) - d;
        const auto next = closest(a, q);
        test(next - q);
        if (glm::length(next - p) < 1e-6f) break;
        p = next;
    }
    return best;
}

} // namespace

Separation separation(const Shape& a, const Shape& b, bool flat) {
    if (a.kind == Kind::Cylinder) return cylinderSeparation(a, b);
    if (b.kind == Kind::Cylinder) {
        const auto s = cylinderSeparation(b, a);
        return {s.distance, -s.normal};
    }
    if (a.kind == Kind::Round) return roundSeparation(a, b, flat);
    if (b.kind == Kind::Round) {
        const auto s = roundSeparation(b, a, flat);
        return {s.distance, -s.normal};
    }
    Separation best{-infinite, {0, 1, 0}};
    const glm::vec3 d = a.center - b.center;
    forEachAxis(a, b, flat, [&](glm::vec3 n) {
        const float distance = apart(a, b, d, n).first;
        if (distance > best.distance + 1e-5f) best = {distance, n};
    });
    return best;
}

Hit sweep(const Shape& a, const Shape& b, const glm::vec3& velocity, float dt, bool flat) {
    if (a.kind == Kind::Round || b.kind == Kind::Round ||
        a.kind == Kind::Cylinder || b.kind == Kind::Cylinder) {
        for (const Shape* t : {&a, &b})
            if (t->kind == Kind::Triangle) {
                // Not towards its plane means never into it. This also keeps
                // round shapes from catching on edges inside a flat floor.
                const Shape& other = t == &a ? b : a;
                glm::vec3 n = t->normal;
                if (glm::dot(other.center - t->center, n) < 0) n = -n;
                if (glm::dot(other.center - t->center, n) - other.extent(-n) > -slop &&
                    glm::dot(velocity, n) * (t == &b ? 1.f : -1.f) >= -still) return {};
            }
        // The distance to a convex shape along a line is convex, so stepping by
        // the current distance over the current speed never jumps past contact.
        Shape moving = a;
        float time = 0;
        for (int i = 0; i < 32 && time <= dt; ++i) { // a graze may never quite arrive
            const auto s = separation(moving, b, flat);
            const float closing = -glm::dot(velocity, s.normal);
            if (time == 0 && s.distance < -slop) return {true, 0, s.normal};
            if (closing <= still) return {};
            const float gap = s.distance + rest;
            if (gap <= 1e-4f) return {true, time, s.normal};
            time += std::max(gap / closing, 1e-6f);
            moving.center = a.center + velocity * time;
        }
        return {};
    }
    const glm::vec3 d = a.center - b.center;
    float enter = -1, leave = infinite;
    Hit hit;
    bool open = false, missed = false;
    Separation deepest{-infinite, {0, 1, 0}};
    forEachAxis(a, b, flat, [&](glm::vec3 n) {
        if (missed) return;
        const auto [distance, behind] = apart(a, b, d, n);
        const float closing = -glm::dot(velocity, n);
        if (distance > deepest.distance + 1e-5f) deepest = {distance, n};
        if (distance > -slop) {
            if (closing <= still) { missed = true; return; }
            const float time = std::max(0.f, (distance + rest) / closing);
            open = true;
            if (time > enter) enter = time, hit.normal = n;
        }
        if (closing > still) leave = std::min(leave, -behind / closing);
        else if (closing < -still) leave = std::min(leave, distance / closing);
    });
    if (missed) return {};
    if (!open) return {true, 0, deepest.normal};
    if (enter > dt || enter > leave) return {};
    hit.found = true;
    hit.time = enter;
    return hit;
}

bool raycast(const Shape& s, const glm::vec3& origin, const glm::vec3& d, bool flat, float& distance, glm::vec3& normal) {
    const glm::vec3 from = origin - s.center;
    float enter = -infinite, leave = infinite;
    if (s.kind == Kind::Cylinder) {
        const auto axis = s.axes[1];
        const float h = glm::length(s.spine), y = glm::dot(from, axis), dy = glm::dot(d, axis);
        const auto offset = from - y * axis, across = d - dy * axis;
        const float a = glm::dot(across, across), b = glm::dot(offset, across);
        const float c = glm::dot(offset, offset) - s.radius * s.radius;
        if (a < 1e-12f) {
            if (c > 0) return false;
        } else {
            const float root = b*b - a*c;
            if (root < 0) return false;
            enter = (-b - std::sqrt(root)) / a;
            leave = (-b + std::sqrt(root)) / a;
            normal = glm::normalize(offset + enter * across);
        }
        if (std::abs(dy) < 1e-8f) {
            if (std::abs(y) > h) return false;
        } else {
            const float cap = -glm::sign(dy) * h;
            const float first = (cap - y) / dy;
            if (first > enter) enter = first, normal = -glm::sign(dy) * axis;
            leave = std::min(leave, (-cap - y) / dy);
        }
        if (enter > leave) return false;
    } else if (s.kind == Kind::Round) {
        glm::vec3 middle(0); // of the ball that is hit
        auto ball = [&](const glm::vec3& at) {
            const glm::vec3 o = from - at;
            const float b = glm::dot(o, d), root = b * b - glm::dot(o, o) + s.radius * s.radius;
            if (root < 0) return false;
            enter = -b - std::sqrt(root);
            middle = at;
            return true;
        };
        const float length = glm::dot(s.spine, s.spine);
        if (length == 0) {
            if (!ball(middle)) return false;
        } else {
            // First the endless cylinder, then the end it leaves the middle at.
            const float speed = glm::dot(d, s.spine) / length, start = glm::dot(from, s.spine) / length;
            const glm::vec3 across = d - s.spine * speed, offset = from - s.spine * start;
            const float a = glm::dot(across, across), b = glm::dot(offset, across);
            const float root = b * b - a * (glm::dot(offset, offset) - s.radius * s.radius);
            if (root < 0) return false;
            enter = a > 1e-8f ? (-b - std::sqrt(root)) / a : speed > 0 ? -infinite : infinite;
            const float at = start + speed * enter;
            if (std::abs(at) <= 1) middle = s.spine * at;
            else if (!ball(at < 0 ? -s.spine : s.spine)) return false;
        }
        normal = (from + d * enter - middle) / std::max(s.radius, 1e-6f);
    } else if (s.kind == Kind::Triangle) {
        const float speed = glm::dot(d, s.normal), height = glm::dot(from - s.corner[0], s.normal);
        if (std::abs(speed) < 1e-8f) return false;
        enter = -height / speed;
        const glm::vec3 p = from + d * enter;
        for (int i = 0; i < 3; ++i) { // a hair wider, so that nothing slips between two triangles
            const glm::vec3 edge = s.corner[(i + 1) % 3] - s.corner[i];
            if (glm::dot(glm::cross(edge, p - s.corner[i]), s.normal) < -1e-5f * glm::length(edge)) return false;
        }
        normal = speed > 0 ? -s.normal : s.normal;
    } else {
        for (int i = 0; i < (flat ? 2 : 3); ++i) {
            const float at = glm::dot(from, s.axes[i]), speed = glm::dot(d, s.axes[i]);
            if (std::abs(speed) < 1e-8f) {
                if (std::abs(at) > s.half[i]) return false;
                continue;
            }
            const float side = speed > 0 ? -1.f : 1.f;
            const float near = (side * s.half[i] - at) / speed;
            if (near > enter) enter = near, normal = s.axes[i] * side;
            leave = std::min(leave, (-side * s.half[i] - at) / speed);
        }
        if (enter > leave) return false;
    }
    if (!(enter >= 0) || enter == infinite) return false;
    distance = enter;
    return true;
}

Shape raised(Shape s, const glm::vec3& up, float amount) {
    const float before = s.extent(up);
    amount = std::min(amount, before); // at most half of it
    if (s.kind == Kind::Cylinder) {
        s.spine = up * (before - amount * .5f);
    } else if (s.kind == Kind::Round) {
        const float after = before - amount * .5f;
        s.spine = up * std::max(after - s.radius, 0.f);
        s.radius = std::min(s.radius, after);
    } else {
        int axis = 0;
        for (int i = 1; i < 3; ++i)
            if (std::abs(glm::dot(s.axes[i], up)) > std::abs(glm::dot(s.axes[axis], up))) axis = i;
        s.half[axis] -= amount * .5f;
    }
    s.center += up * (amount * .5f);
    return s;
}

Shape boxAround(const glm::mat4& world, const glm::vec3& lo, const glm::vec3& hi) {
    const Transform pose = Transform::fromMatrix(world, {});
    Shape s;
    s.center = world * glm::vec4((lo + hi) * .5f, 1);
    s.axes = glm::mat3(pose.rotationMatrix());
    s.half = glm::abs(hi - lo) * glm::abs(pose.scale) * .5f;
    return s;
}

Shape triangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
    Shape s;
    s.kind = Kind::Triangle;
    s.center = (a + b + c) / 3.f;
    s.corner[0] = a - s.center, s.corner[1] = b - s.center, s.corner[2] = c - s.center;
    const glm::vec3 n = glm::cross(b - a, c - a);
    const float length = glm::length(n);
    s.normal = length > 1e-10f ? n / length : glm::vec3(0); // zero for a needle without a surface
    return s;
}

Placed place(Scene& scene, Entity& e, ColliderComponent& c) {
    using Collider = ColliderComponent::Shape;
    const bool flat = scene.is2D;
    Placed out{e, c, {}, nullptr, e.worldMatrix(flat)};
    if (c.shape == Collider::Mesh) {
        const auto* drawn = e.get<MeshRendererComponent>();
        const std::string& source = c.mesh.empty() && drawn ? drawn->meshSource : c.mesh;
        if (c.surfaceSource != source) {
            c.surfaceSource = source;
            std::string error = "works in 3D only";
            c.surface = flat ? nullptr : loadCollisionMesh(scene, source, error);
            if (!c.surface) warn("The mesh collider of " + e.name + " does nothing: " + source + " " + error);
        }
        out.mesh = c.surface.get();
        if (!out.mesh) return out;
        const Aabb box = out.mesh->tree().bounds();
        out.shape = boxAround(out.world, box.lo, box.hi);
        return out;
    }
    out.shape = boxAround(out.world, c.offset - c.size * .5f, c.offset + c.size * .5f);
    if (c.shape == Collider::Box) return out;
    const glm::vec3 scale = glm::abs(Transform::fromMatrix(out.world, {}).scale);
    Shape& s = out.shape;
    s.kind = Kind::Round;
    if (c.shape == Collider::Sphere) {
        s.radius = std::abs(c.radius) * std::max({scale.x, scale.y, flat ? 0.f : scale.z});
    } else {
        s.radius = std::abs(c.radius) * std::max(scale.x, flat ? 0.f : scale.z);
        const float half = std::abs(c.height) * scale.y * .5f;
        if (c.shape == Collider::Cylinder && !flat) {
            s.kind = Kind::Cylinder;
            s.spine = s.axes[1] * half;
        } else s.spine = s.axes[1] * std::max(half - s.radius, 0.f);
    }
    return out;
}

} // namespace vke::shapes
