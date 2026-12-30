#include "vke/Physics.hpp"

#include "vke/Portal.hpp"
#include "vke/Scene.hpp"
#include "vke/Tilemap.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>
#include <unordered_map>

namespace vke {

namespace {

// Resting colliders overlap by a hair, between `rest` and `slop`. A pair that
// overlaps no more than that on some axis counts as touching there, not as
// inside each other. Without the tolerance, a box sliding over a row of tiles
// would catch on the side of the next tile.
constexpr float slop = .005f, rest = .0025f, touchDistance = .01f;
constexpr float still = 1e-4f;       // slower than this is not approaching
constexpr float bounceSpeed = 1;     // slower impacts do not bounce
constexpr int iterations = 8;
constexpr float infinite = std::numeric_limits<float>::infinity();

struct Shape {
    glm::vec3 center{0}, half{0};
    glm::mat3 axes{1};
    float radius = 0;
    bool sphere = false;

    float extent(const glm::vec3& n) const { // half the size along a direction
        if (sphere) return radius;
        float sum = 0;
        for (int i = 0; i < 3; ++i) sum += half[i] * std::abs(glm::dot(axes[i], n));
        return sum;
    }
};

struct Body {
    Entity* entity;
    RigidBodyComponent* component;
    glm::vec3 position, velocity;
    float inverseMass;
    glm::vec3 pull;             // acceleration by gravity
    glm::vec3 incoming{0};      // velocity until the bounce
    float bouncedAt = 0;        // when in the step it happened
    bool supported = false;     // stands on something that cannot give way
};

struct Item {
    Entity* entity;
    const ColliderComponent* collider;
    int body; // -1 = static
    Shape shape;
    glm::vec3 lo, hi;
    int opening = -1;     // the portal this collider reaches into
    bool frame = false;   // the edge of a portal, for one body only
};

// A portal that leads somewhere.
struct Opening {
    Entity *entry, *exit;
    glm::vec3 center, right, up, normal;
    glm::vec2 half;
};
constexpr float portalGap = .03f;  // how far a portal may float in front of its wall
constexpr float portalReach = 4;   // how far back its edges go

struct Separation {
    float distance; // negative = overlap
    glm::vec3 normal;
};

// Calls visit(axis) for each direction that can separate two boxes.
template <typename Visit>
void forEachAxis(const Shape& a, const Shape& b, bool flat, Visit&& visit) {
    for (int i = 0; i < (flat ? 2 : 3); ++i) visit(b.axes[i]);
    if (a.axes == b.axes) return;
    for (int i = 0; i < (flat ? 2 : 3); ++i) visit(a.axes[i]);
    if (flat) return;
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 3; ++k) {
            const glm::vec3 n = glm::cross(a.axes[i], b.axes[k]);
            if (const float length = glm::length(n); length > 1e-3f) visit(n / length);
        }
}

Separation ballSeparation(const Shape& ball, const Shape& other, bool flat) {
    glm::vec3 d = ball.center - other.center;
    if (flat) d.z = 0;
    if (other.sphere) {
        const float length = glm::length(d);
        return {length - ball.radius - other.radius, length > 1e-6f ? d / length : glm::vec3(0, 1, 0)};
    }
    glm::vec3 local = glm::transpose(other.axes) * d;
    if (flat) local.z = 0;
    const glm::vec3 outside = local - glm::clamp(local, -other.half, other.half);
    if (const float length = glm::length(outside); length > 1e-6f)
        return {length - ball.radius, other.axes * (outside / length)};
    int nearest = 0; // the center is inside: leave through the nearest side
    for (int i = 1; i < (flat ? 2 : 3); ++i)
        if (other.half[i] - std::abs(local[i]) < other.half[nearest] - std::abs(local[nearest])) nearest = i;
    return {std::abs(local[nearest]) - other.half[nearest] - ball.radius,
            other.axes[nearest] * (local[nearest] < 0 ? -1.f : 1.f)};
}

// The normal points from b to a.
Separation separation(const Shape& a, const Shape& b, bool flat) {
    if (a.sphere) return ballSeparation(a, b, flat);
    if (b.sphere) {
        auto s = ballSeparation(b, a, flat);
        return {s.distance, -s.normal};
    }
    Separation best{-infinite, {0, 1, 0}};
    const glm::vec3 d = a.center - b.center;
    forEachAxis(a, b, flat, [&](glm::vec3 n) {
        float along = glm::dot(d, n);
        if (along < 0) n = -n, along = -along;
        const float distance = along - a.extent(n) - b.extent(n);
        if (distance > best.distance + 1e-5f) best = {distance, n};
    });
    return best;
}

struct Hit {
    bool found = false;
    float time = 0; // until they touch
    glm::vec3 normal{0};
};

// When does `a`, moving with `velocity` relative to `b`, touch it within `dt`?
Hit sweep(const Shape& a, const Shape& b, const glm::vec3& velocity, float dt, bool flat) {
    if (a.sphere || b.sphere) {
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
    bool apart = false, missed = false;
    Separation deepest{-infinite, {0, 1, 0}};
    forEachAxis(a, b, flat, [&](glm::vec3 n) {
        if (missed) return;
        float along = glm::dot(d, n);
        if (along < 0) n = -n, along = -along;
        const float reach = a.extent(n) + b.extent(n), distance = along - reach;
        const float closing = -glm::dot(velocity, n);
        if (distance > deepest.distance + 1e-5f) deepest = {distance, n};
        if (distance > -slop) {
            if (closing <= still) { missed = true; return; }
            const float time = std::max(0.f, (distance + rest) / closing);
            apart = true;
            if (time > enter) enter = time, hit.normal = n;
        }
        if (closing > still) leave = std::min(leave, (along + reach) / closing);
        else if (closing < -still) leave = std::min(leave, distance / closing);
    });
    if (missed) return {};
    if (!apart) return {true, 0, deepest.normal};
    if (enter > dt || enter > leave) return {};
    hit.found = true;
    hit.time = enter;
    return hit;
}

Shape shapeOf(const Entity& e, const ColliderComponent& c, bool flat) {
    const glm::mat4 world = e.worldMatrix(flat);
    const Transform pose = Transform::fromMatrix(world, {});
    Shape s;
    s.center = world * glm::vec4(c.offset, 1);
    s.axes = glm::mat3(pose.rotationMatrix());
    const glm::vec3 scale = glm::abs(pose.scale);
    s.half = glm::abs(c.size) * scale * .5f;
    s.sphere = c.shape == ColliderComponent::Shape::Sphere;
    s.radius = std::abs(c.radius) * std::max({scale.x, scale.y, flat ? 0.f : scale.z});
    return s;
}

template <class Visit>
void forEachShape(Scene& scene, Visit visit) {
    scene.forEach<ColliderComponent>([&](Entity& entity, ColliderComponent& c) {
        visit(entity, c, shapeOf(entity, c, scene.is2D));
    });
    if (!scene.is2D) return;
    scene.forEach<TilemapComponent>([&](Entity& entity, TilemapComponent& map) {
        forEachTileRun(map, [&](const Tile& tile, glm::vec2 center, glm::vec2 size) {
            if (!tile.solid) return;
            ColliderComponent box;
            box.offset = {center, 0};
            box.size = {size, 1};
            // Items retain the material while solving, not the temporary box.
            static const ColliderComponent material;
            visit(entity, material, shapeOf(entity, box, true));
        });
    });
}

bool close(const glm::vec3& a, const glm::vec3& b) {
    return glm::length(a - b) <= 1e-4f * (1 + glm::length(b));
}

} // namespace

void Physics::reset() {
    touching_.clear();
    events_.clear();
    portalEvents_.clear();
}

RayHit Physics::raycast(Scene& scene, const glm::vec3& origin, const glm::vec3& direction, float distance,
                        const Entity* ignore) {
    RayHit best;
    best.distance = distance;
    if (direction == glm::vec3(0)) return best;
    const glm::vec3 d = glm::normalize(direction);
    forEachShape(scene, [&](Entity& entity, const ColliderComponent& collider, const Shape& s) {
        if (collider.trigger || (ignore && (&entity == ignore || entity.isDescendantOf(*ignore)))) return;
        const glm::vec3 from = origin - s.center;
        float enter = -infinite, leave = infinite;
        glm::vec3 normal{0};
        if (s.sphere) {
            const float b = glm::dot(from, d), c = glm::dot(from, from) - s.radius * s.radius, root = b * b - c;
            if (root < 0) return;
            enter = -b - std::sqrt(root);
            normal = (from + d * enter) / std::max(s.radius, 1e-6f);
        } else {
            for (int i = 0; i < (scene.is2D ? 2 : 3); ++i) {
                const float at = glm::dot(from, s.axes[i]), speed = glm::dot(d, s.axes[i]);
                if (std::abs(speed) < 1e-8f) {
                    if (std::abs(at) > s.half[i]) enter = infinite;
                    continue;
                }
                const float side = speed > 0 ? -1.f : 1.f;
                const float near = (side * s.half[i] - at) / speed;
                if (near > enter) enter = near, normal = s.axes[i] * side;
                leave = std::min(leave, (-side * s.half[i] - at) / speed);
            }
            if (enter > leave) return;
        }
        // From inside, the shape is not in the way.
        if (enter < 0 || enter >= best.distance) return;
        best = {&entity, origin + d * enter, normal, enter};
    });
    return best;
}

void Physics::prepare(Scene& scene) {
    scene.forEach<RigidBodyComponent>([](Entity& e, RigidBodyComponent& body) {
        const glm::vec3 position = e.worldPosition();
        if (body.placed && close(position, body.shown)) {
            if (body.shown != body.current) e.setWorldPosition(body.current);
        } else
            body.previous = body.current = position;
        body.placed = true;
    });
}

void Physics::interpolate(Scene& scene, float alpha) {
    // A callback may have moved a body since the last step. It stays there.
    scene.forEach<RigidBodyComponent>([](Entity& e, RigidBodyComponent& body) {
        const glm::vec3 position = e.worldPosition();
        if (!body.placed || close(position, body.current)) return;
        body.previous = body.current = position;
        body.cameOut = glm::vec4(0);
    });
    scene.forEach<RigidBodyComponent>([alpha](Entity& e, RigidBodyComponent& body) {
        if (!body.placed) return;
        body.shown = glm::mix(body.previous, body.current, alpha);
        // Never show a body behind the portal it has just come out of.
        if (const glm::vec3 n(body.cameOut); body.cameOut != glm::vec4(0))
            if (const float behind = glm::dot(n, body.shown) + body.cameOut.w; behind < .002f)
                body.shown += n * (.002f - behind);
        if (body.shown != e.worldPosition()) e.setWorldPosition(body.shown);
    });
}

void Physics::step(Scene& scene, float dt) {
    events_.clear();
    portalEvents_.clear();
    const bool flat = scene.is2D;
    const float pull = glm::length(gravity);
    const glm::vec3 up = pull > 0 ? -gravity / pull : glm::vec3(0);

    // ---- collect ----------------------------------------------------------
    std::vector<Body> bodies;
    std::vector<Item> items;
    std::unordered_map<const Entity*, int> bodyOf;
    scene.forEach<RigidBodyComponent>([&](Entity& e, RigidBodyComponent& c) {
        glm::vec3 velocity = c.velocity, acceleration = c.kinematic ? glm::vec3(0) : gravity * c.gravityScale;
        if (flat) velocity.z = acceleration.z = 0;
        if (!c.kinematic) velocity = (velocity + acceleration * dt) / (1 + std::max(c.damping, 0.f) * dt);
        c.grounded = false;
        bodyOf[&e] = static_cast<int>(bodies.size());
        bodies.push_back({&e, &c, e.worldPosition(), velocity, c.kinematic ? 0 : 1 / std::max(c.mass, .001f), acceleration});
    });
    forEachShape(scene, [&](Entity& e, const ColliderComponent& c, const Shape& shape) {
        Item item{&e, &c, -1, shape, {}, {}};
        // A collider moves with the nearest body above it.
        for (const Entity* above = &e; above && item.body < 0; above = above->parent())
            if (auto it = bodyOf.find(above); it != bodyOf.end()) item.body = it->second;
        const glm::vec3 extent{item.shape.extent({1, 0, 0}), item.shape.extent({0, 1, 0}),
                               flat ? 1 : item.shape.extent({0, 0, 1})};
        // Bodies can be pushed faster than they started, so leave some room.
        const glm::vec3 travel = item.body < 0 ? glm::vec3(0) : glm::abs(bodies[item.body].velocity) * dt * 1.5f;
        item.lo = item.shape.center - extent - travel - .05f;
        item.hi = item.shape.center + extent + travel + .05f;
        items.push_back(item);
    });

    // ---- portals ------------------------------------------------------------
    std::vector<Opening> openings;
    if (!flat)
        scene.forEach<PortalComponent>([&](Entity& e, PortalComponent& portal) {
            Entity* exit = portalExit(scene, e);
            if (!exit) return;
            const glm::mat4 pose = e.worldPose();
            openings.push_back({&e, exit, pose[3], pose[0], pose[1], pose[2], portal.size * .5f});
        });
    const size_t realItems = items.size();
    ColliderComponent frameCollider;
    for (Body& body : bodies) body.component->through = 0;
    for (size_t i = 0; i < realItems && !openings.empty(); ++i) {
        if (items[i].body < 0 || items[i].collider->trigger || bodies[items[i].body].component->kinematic) continue;
        const Shape s = items[i].shape;
        Body& body = bodies[items[i].body];
        for (size_t k = 0; k < openings.size(); ++k) {
            const Opening& o = openings[k];
            // Only from the front. Whatever has passed comes out elsewhere.
            if (glm::dot(body.position - o.center, o.normal) < -.05f) continue;
            const glm::vec3 d = s.center - o.center;
            const float ahead = glm::dot(d, o.normal) - s.extent(o.normal);
            const float closing = std::max(0.f, -glm::dot(body.velocity, o.normal)) * dt * 1.5f;
            if (ahead - closing > portalGap || ahead < -portalReach) continue;
            if (std::abs(glm::dot(d, o.right)) - s.extent(o.right) >= o.half.x ||
                std::abs(glm::dot(d, o.up)) - s.extent(o.up) >= o.half.y) continue;
            items[i].opening = static_cast<int>(k);
            if (ahead < 0) body.component->through = o.entry->uuid();
            break;
        }
    }

    // ---- find pairs that may touch ----------------------------------------
    std::vector<int> order(items.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return items[a].lo.x < items[b].lo.x; });
    struct Pair {
        int a, b;
        bool trigger;
        float bounce = 0, speed = 0;
        bool met = false; // touched at any point of this step
        glm::vec3 normal{0};
        float time = 0;
    };
    std::vector<Pair> pairs;
    // Through a portal, a body does not touch the wall or anything behind it.
    auto behindPortal = [&](const Item& through, const Item& other) {
        if (through.opening < 0) return false;
        const Opening& o = openings[through.opening];
        return glm::dot(other.shape.center - o.center, o.normal) + other.shape.extent(o.normal) <= portalGap;
    };
    for (size_t i = 0; i < order.size(); ++i)
        for (size_t k = i + 1; k < order.size() && items[order[k]].lo.x <= items[order[i]].hi.x; ++k) {
            const int a = std::min(order[i], order[k]), b = std::max(order[i], order[k]);
            const Item &p = items[a], &q = items[b];
            if (p.body == q.body) continue; // both static, or parts of one body
            if (p.lo.y > q.hi.y || q.lo.y > p.hi.y) continue;
            if (!flat && (p.lo.z > q.hi.z || q.lo.z > p.hi.z)) continue;
            if (behindPortal(p, q) || behindPortal(q, p)) continue;
            pairs.push_back({a, b, p.collider->trigger || q.collider->trigger});
        }
    // Four blocks stand in for the wall around the opening.
    for (size_t i = 0; i < realItems; ++i) {
        if (items[i].opening < 0) continue;
        const Opening& o = openings[items[i].opening];
        constexpr float width = 2;
        for (int side = 0; side < 4; ++side) {
            Item frame{o.entry, &frameCollider, -1, {}, {}, {}};
            frame.frame = true;
            const bool horizontal = side < 2;
            const float sign = side % 2 ? 1.f : -1.f;
            frame.shape.axes = glm::mat3(o.right, o.up, o.normal);
            frame.shape.half = horizontal ? glm::vec3(width / 2, o.half.y + width, portalReach / 2)
                                          : glm::vec3(o.half.x + width, width / 2, portalReach / 2);
            frame.shape.center = o.center - o.normal * (portalReach / 2 + .01f) +
                                 (horizontal ? o.right * (o.half.x + width / 2) : o.up * (o.half.y + width / 2)) * sign;
            pairs.push_back({static_cast<int>(i), static_cast<int>(items.size()), false});
            items.push_back(frame);
        }
    }
    // Results must not depend on how the sweep ordered equal positions.
    std::sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) { return std::tie(x.a, x.b) < std::tie(y.a, y.b); });

    auto velocity = [&](int item) { return items[item].body < 0 ? glm::vec3(0) : bodies[items[item].body].velocity; };
    auto inverseMass = [&](int item) { return items[item].body < 0 ? 0.f : bodies[items[item].body].inverseMass; };
    auto push = [&](const Pair& pair, const glm::vec3& impulse) {
        if (int i = items[pair.a].body; i >= 0) bodies[i].velocity += impulse * bodies[i].inverseMass;
        if (int i = items[pair.b].body; i >= 0) bodies[i].velocity -= impulse * bodies[i].inverseMass;
    };
    auto test = [&](Pair& pair) {
        const Hit hit = sweep(items[pair.a].shape, items[pair.b].shape, velocity(pair.a) - velocity(pair.b), dt, flat);
        if (hit.found) {
            const float speed = -glm::dot(velocity(pair.a) - velocity(pair.b), hit.normal);
            if (!pair.met) pair.normal = hit.normal, pair.speed = std::max(speed, 0.f);
            const float bounciness = std::max(items[pair.a].collider->bounciness, items[pair.b].collider->bounciness);
            if (!pair.met && !pair.trigger && speed > bounceSpeed && bounciness > 0) {
                // `speed` includes gravity for the whole step. Only the part
                // before the impact adds to it, the rest slows the way back.
                auto pull = [&](int item) { return items[item].body < 0 ? glm::vec3(0) : bodies[items[item].body].pull; };
                const float late = -glm::dot(pull(pair.a) - pull(pair.b), hit.normal) * (dt - hit.time);
                pair.bounce = std::max((speed - late) * bounciness - late, 0.f);
                for (int item : {pair.a, pair.b})
                    if (int i = items[item].body; i >= 0 && !bodies[i].bouncedAt)
                        bodies[i].incoming = bodies[i].velocity, bodies[i].bouncedAt = hit.time;
            }
            pair.met = true;
        }
        return hit;
    };

    // ---- solve velocities, earliest contact first ---------------------------
    std::vector<Pair*> upcoming;
    for (int iteration = 0; iteration < iterations; ++iteration) {
        upcoming.clear();
        for (Pair& pair : pairs) {
            if (pair.trigger || inverseMass(pair.a) + inverseMass(pair.b) == 0) continue;
            const Hit hit = sweep(items[pair.a].shape, items[pair.b].shape, velocity(pair.a) - velocity(pair.b), dt, flat);
            if (!hit.found) continue;
            pair.time = hit.time;
            upcoming.push_back(&pair);
        }
        std::stable_sort(upcoming.begin(), upcoming.end(), [](const Pair* x, const Pair* y) { return x->time < y->time; });
        bool changed = false;
        for (Pair* pair : upcoming) {
            // An earlier contact may have changed the course already.
            const Hit hit = test(*pair);
            if (!hit.found) continue;
            const float mass = inverseMass(pair->a) + inverseMass(pair->b);
            const glm::vec3 relative = velocity(pair->a) - velocity(pair->b);
            const float along = glm::dot(relative, hit.normal);
            // Allow the distance that is left, or bounce back.
            const float wanted = pair->bounce > 0 ? pair->bounce : along * hit.time / dt;
            const float impulse = (wanted - along) / mass;
            if (impulse <= 0) continue;
            push(*pair, hit.normal * impulse);
            // Friction comes from surfaces that carry weight. Walls have none,
            // so characters that push against them do not stick.
            const float friction = std::sqrt(std::max(items[pair->a].collider->friction, 0.f) *
                                             std::max(items[pair->b].collider->friction, 0.f)) *
                                   std::abs(glm::dot(hit.normal, up));
            const glm::vec3 slide = relative - hit.normal * along;
            if (const float speed = glm::length(slide); speed > 0 && friction > 0)
                push(*pair, -slide / speed * std::min(friction * impulse, speed / mass));
            changed = true;
        }
        if (!changed) break;
    }
    for (Pair& pair : pairs)
        if (!pair.met) test(pair); // triggers, and pairs that nothing can move

    // Passing the weight of a stack down to the ground would take many more
    // iterations. Finish from the bottom up instead: whatever stands on solid
    // ground counts as solid ground for what stands on it.
    std::vector<Pair*> standing;
    for (Pair& pair : pairs)
        if (!pair.trigger && pair.met && std::abs(glm::dot(pair.normal, up)) > .6f) standing.push_back(&pair);
    auto lower = [&](const Pair& pair) { return glm::dot(pair.normal, up) > 0 ? pair.b : pair.a; };
    std::stable_sort(standing.begin(), standing.end(), [&](const Pair* x, const Pair* y) {
        return glm::dot(items[lower(*x)].shape.center, up) < glm::dot(items[lower(*y)].shape.center, up);
    });
    auto solid = [&](int item) { return inverseMass(item) == 0 || bodies[items[item].body].supported; };
    for (Pair* pair : standing) {
        const int below = lower(*pair), above = below == pair->a ? pair->b : pair->a;
        if (!solid(below) || inverseMass(above) == 0) continue;
        Body& body = bodies[items[above].body];
        const Hit hit = sweep(items[pair->a].shape, items[pair->b].shape, velocity(pair->a) - velocity(pair->b), dt, flat);
        if (hit.found) {
            const float along = glm::dot(velocity(pair->a) - velocity(pair->b), hit.normal);
            if (const float change = along * hit.time / dt - along; change > 0)
                body.velocity += hit.normal * (above == pair->a ? change : -change);
        }
        body.supported = true;
    }

    // ---- move ---------------------------------------------------------------
    std::vector<glm::vec3> moved(bodies.size());
    for (size_t i = 0; i < bodies.size(); ++i)
        moved[i] = bodies[i].incoming * bodies[i].bouncedAt + bodies[i].velocity * (dt - bodies[i].bouncedAt);
    auto shape = [&](int item) {
        Shape s = items[item].shape;
        if (items[item].body >= 0) s.center += moved[items[item].body];
        return s;
    };
    // Resolve overlap that velocities cannot explain, such as spawning inside
    // something, a little at a time.
    for (int pass = 0; pass < 4; ++pass)
        for (const Pair& pair : pairs) {
            float a = inverseMass(pair.a), b = inverseMass(pair.b);
            if (pair.trigger || a + b == 0) continue;
            const auto s = separation(shape(pair.a), shape(pair.b), flat);
            if (s.distance >= -slop) continue;
            const float tilt = glm::dot(s.normal, up);
            if (tilt > .6f && a > 0 && b > 0 && solid(pair.b)) b = 0;
            if (tilt < -.6f && a > 0 && b > 0 && solid(pair.a)) a = 0;
            const glm::vec3 correction = s.normal * std::min((-s.distance - rest) * .4f, .2f) / (a + b);
            if (int i = items[pair.a].body; i >= 0) moved[i] += correction * a;
            if (int i = items[pair.b].body; i >= 0) moved[i] -= correction * b;
        }

    // ---- report ---------------------------------------------------------------
    std::map<std::pair<uint64_t, uint64_t>, Contact> now;
    for (const Pair& pair : pairs) {
        const auto s = separation(shape(pair.a), shape(pair.b), flat);
        const bool touches = s.distance <= (pair.trigger ? 0 : touchDistance);
        if (!touches && !pair.met) continue;
        const Item &a = items[pair.a], &b = items[pair.b];
        const glm::vec3 normal = pair.met ? pair.normal : s.normal;
        if (!b.frame) now[{a.entity->uuid(), b.entity->uuid()}] = {pair.trigger, normal, pair.speed};
        if (pair.trigger || !touches) continue;
        if (a.body >= 0 && glm::dot(s.normal, up) > .6f) bodies[a.body].component->grounded = true;
        if (b.body >= 0 && glm::dot(s.normal, up) < -.6f) bodies[b.body].component->grounded = true;
    }
    using Type = ContactEvent::Type;
    for (const auto& [ids, contact] : touching_)
        if (const auto it = now.find(ids); it == now.end() || it->second.trigger != contact.trigger)
            events_.push_back({contact.trigger ? Type::TriggerExit : Type::CollisionExit, ids.first, ids.second, contact.normal, 0});
    for (const auto& [ids, contact] : now)
        if (const auto it = touching_.find(ids); it == touching_.end() || it->second.trigger != contact.trigger)
            events_.push_back({contact.trigger ? Type::TriggerEnter : Type::CollisionEnter, ids.first, ids.second, contact.normal, contact.speed});
    touching_ = std::move(now);

    for (size_t i = 0; i < bodies.size(); ++i) {
        RigidBodyComponent& c = *bodies[i].component;
        c.previous = bodies[i].position;
        c.velocity = bodies[i].velocity;
        c.current = c.shown = bodies[i].position + moved[i];
        c.placed = true;
        c.cameOut = glm::vec4(0);
        if (moved[i] != glm::vec3(0)) bodies[i].entity->setWorldPosition(c.current);

        for (const Opening& o : openings) {
            if (c.kinematic) break;
            const float before = glm::dot(c.previous - o.center, o.normal), after = glm::dot(c.current - o.center, o.normal);
            if (before < -.05f || after >= 0) continue;
            const glm::vec3 at = glm::mix(c.previous, c.current, before > 0 ? before / (before - after) : 0.f) - o.center;
            if (std::abs(glm::dot(at, o.right)) > o.half.x || std::abs(glm::dot(at, o.up)) > o.half.y) continue;
            const glm::mat4 passage = portalPassage(*o.entry, *o.exit);
            c.previous = passage * glm::vec4(c.previous, 1);
            c.current = c.shown = passage * glm::vec4(c.current, 1);
            c.velocity = glm::mat3(passage) * c.velocity;
            const glm::mat4 out = o.exit->worldPose();
            c.cameOut = glm::vec4(glm::vec3(out[2]), -glm::dot(glm::vec3(out[2]), glm::vec3(out[3])));
            Entity& e = *bodies[i].entity;
            if (!c.keepUpright) e.setWorldMatrix(passage * e.worldMatrix());
            e.setWorldPosition(c.current);
            // It is now in front of the exit, still reaching through it.
            if (c.through) c.through = o.exit->uuid();
            portalEvents_.push_back({e.uuid(), o.entry->uuid(), o.exit->uuid()});
            break;
        }
    }
    // A body below another one has been dragged along.
    for (const Body& body : bodies)
        if (const glm::vec3 at = body.component->current; body.entity->parent() && body.entity->worldPosition() != at)
            body.entity->setWorldPosition(at);
}

} // namespace vke
