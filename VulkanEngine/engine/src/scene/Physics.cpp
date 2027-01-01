#include "vke/Physics.hpp"

#include "Shapes.hpp"
#include "vke/Portal.hpp"

#include <glm/gtc/quaternion.hpp>

#include <tuple>
#include <unordered_map>

namespace vke {

using namespace shapes;

namespace {

constexpr float bounceSpeed = 1;     // slower impacts do not bounce
constexpr int iterations = 8;

struct Body {
    Entity* entity;
    RigidBodyComponent* component;
    glm::vec3 position, velocity;
    float inverseMass;
    glm::vec3 pull;             // acceleration by gravity
    glm::vec3 incoming{0};      // velocity until the bounce
    float bouncedAt = 0;        // when in the step it happened
    bool restingSurface = false, canSleep = false, struck = false;
    bool supported = false;     // stands on something that cannot give way
    int walker = -1;
    float volume = 0;
    glm::vec3 center{0};       // center of mass in world space
    glm::mat3 inverseInertia{0}, turn{1};

    bool spins() const { return volume > 0; }
    glm::vec3 spinVelocity(glm::vec3 arm) const {
        return glm::cross(component->angularVelocity, arm);
    }
    float angularMass(glm::vec3 arm, glm::vec3 direction) const {
        const auto axis = glm::cross(arm, direction);
        return glm::dot(axis, inverseInertia * axis);
    }
    void apply(glm::vec3 arm, glm::vec3 impulse) {
        velocity += inverseMass * impulse;
        component->angularVelocity += inverseInertia * glm::cross(arm, impulse);
    }
};

struct Item {
    Entity* entity;
    const ColliderComponent* collider;
    int body; // -1 = static
    Shape shape;
    Aabb box;
    const CollisionMesh* mesh = nullptr; // its triangles become items of their own when needed
    glm::mat4 world{1};
    int opening = -1;     // the portal this collider reaches into
    bool frame = false;   // the edge of a portal, for one body only
};

// Inertia per unit mass in principal axes. Split a capsule into a cylinder
// and two solid hemispheres whose centers of mass are 3r/8 from their bases.
struct MassProperties { float volume; glm::vec3 inertia; };
MassProperties propertiesOf(const Shape& s) {
    if (s.kind == Shape::Kind::Box) {
        const auto h = s.half, q = h * h;
        return {8 * h.x * h.y * h.z, glm::vec3(q.y + q.z, q.z + q.x, q.x + q.y) / 3.f};
    }
    const float r = s.radius, l = glm::length(s.spine);
    const float barrel = 2 * l, caps = s.kind == Shape::Kind::Cylinder ? 0.f : 4 * r / 3, total = barrel + caps;
    if (total <= 0) return {};
    const float across = (barrel * (.25f*r*r + l*l/3) + caps * (.4f*r*r + l*l + .75f*l*r)) / total;
    return {glm::pi<float>() * r*r * total, {across, (.5f*barrel + .4f*caps) * r*r / total, across}};
}

// A point on the supporting feature closest to the other body's contact.
// Near-parallel faces share the load across their width instead of alternating
// between opposite corners every step.
glm::vec3 support(const Shape& s, glm::vec3 n, glm::vec3 target) {
    if (s.kind == Shape::Kind::Triangle) return target + n * (s.extent(n) - glm::dot(target - s.center, n));
    if (s.kind == Shape::Kind::Round || s.kind == Shape::Kind::Cylinder) {
        const float h = glm::dot(n, s.spine);
        const float t = std::abs(h) > rest ? glm::sign(h) :
            glm::clamp(glm::dot(target - s.center, s.spine) / std::max(glm::dot(s.spine, s.spine), 1e-10f), -1.f, 1.f);
        if (s.kind == Shape::Kind::Cylinder) {
            const auto axis = s.axes[1];
            auto radial = n - axis * glm::dot(n, axis);
            if (glm::length(radial) * s.radius > rest) radial = glm::normalize(radial) * s.radius;
            else {
                radial = target - s.center;
                radial -= axis * glm::dot(radial, axis);
                if (glm::length(radial) > s.radius) radial = glm::normalize(radial) * s.radius;
            }
            return s.center + radial + t * s.spine;
        }
        return s.center + n * s.radius + t * s.spine;
    }
    glm::vec3 p = glm::clamp(glm::transpose(s.axes) * (target - s.center), -s.half, s.half);
    for (int i = 0; i < 3; ++i) {
        const float h = glm::dot(n, s.axes[i]) * s.half[i];
        if (std::abs(h) > std::max(rest, .02f * s.half[i])) p[i] = glm::sign(h) * s.half[i];
    }
    return s.center + s.axes * p;
}

// A portal that leads somewhere.
struct Opening {
    Entity *entry, *exit;
    glm::vec3 center, right, up, normal;
    glm::vec2 half;
};
constexpr float portalGap = .03f;  // how far a portal may float in front of its wall
constexpr float portalReach = 4;   // how far back its edges go

// A body with a CharacterComponent.
struct Walker {
    int body, item = -1;  // the collider it walks with
    Shape raised{};       // that without the part that climbs steps
    float lift = 0;       // the height of that part
    float level = 1;      // cosine of the steepest ground it stands on
    float ahead = 0;      // how far up or down a slope can take it in this step
    float reach = 0;      // how far down it follows the ground
    bool walking = false; // was standing, and is not jumping
    glm::vec3 carried{0}; // by the ground
    glm::vec3 wish{0};    // where it wants to go, without that
};

// Is n a direction the shape's surface faces, and not that of an edge?
bool faces(const Shape& s, const glm::vec3& n) {
    if (s.kind == Shape::Kind::Round) return true;
    if (s.kind == Shape::Kind::Cylinder) {
        const float axial = std::abs(glm::dot(s.axes[1], n));
        return axial < .001f || axial > .999f;
    }
    if (s.kind == Shape::Kind::Triangle) return std::abs(glm::dot(s.normal, n)) > .999f;
    return std::max({std::abs(glm::dot(s.axes[0], n)), std::abs(glm::dot(s.axes[1], n)), std::abs(glm::dot(s.axes[2], n))}) > .999f;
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
                        const Entity* ignore, int layerMask) {
    RayHit best;
    best.distance = distance;
    if (!layerMask || direction == glm::vec3(0)) return best;
    const glm::vec3 d = glm::normalize(direction);
    forEachCollider(scene, [&](const Placed& c) {
        if (c.collider.trigger || !(layerMask & ColliderComponent::layerBit(c.collider.layer))) return;
        if (ignore && (&c.entity == ignore || c.entity.isDescendantOf(*ignore))) return;
        auto test = [&](const Shape& s) {
            float at;
            glm::vec3 normal{0};
            if (shapes::raycast(s, origin, d, scene.is2D, at, normal) && at < best.distance)
                best = {&c.entity, origin + d * at, normal, at};
        };
        if (!c.mesh) return test(c.shape);
        if (glm::determinant(glm::mat3(c.world)) == 0) return;
        const glm::mat4 toLocal = glm::inverse(c.world);
        c.mesh->tree().along(toLocal * glm::vec4(origin, 1), glm::mat3(toLocal) * d, best.distance, [&](int i) {
            glm::vec3 p[3];
            for (int k = 0; k < 3; ++k) p[k] = c.world * glm::vec4(c.mesh->corner(i, k), 1);
            if (const Shape s = triangle(p[0], p[1], p[2]); s.normal != glm::vec3(0)) test(s);
        });
    });
    return best;
}

std::vector<std::pair<glm::vec3, glm::vec3>> Physics::outline(Scene& scene, Entity& entity) {
    std::vector<std::pair<glm::vec3, glm::vec3>> lines;
    auto* collider = entity.get<ColliderComponent>();
    if (!collider) return lines;
    const Placed placed = place(scene, entity, *collider);
    const Shape& s = placed.shape;
    if (collider->shape == ColliderComponent::Shape::Mesh) {
        if (!placed.mesh) return lines;
        const auto& p = placed.mesh->positions();
        for (const auto& [a, b] : placed.mesh->edges())
            lines.emplace_back(placed.world * glm::vec4(p[a], 1), placed.world * glm::vec4(p[b], 1));
    } else if (s.kind == Shape::Kind::Box) {
        const int corners = scene.is2D ? 4 : 8;
        auto corner = [&](int i) {
            return s.center + s.axes * (s.half * glm::vec3(i & 1 ? 1 : -1, i & 2 ? 1 : -1, scene.is2D ? 0 : i & 4 ? 1 : -1));
        };
        for (int i = 0; i < corners; ++i)
            for (int bit = 1; bit < corners; bit *= 2)
                if (!(i & bit)) lines.emplace_back(corner(i), corner(i | bit));
    } else {
        // Circles around each axis. Along the spine they come apart into halves.
        constexpr int parts = 40;
        for (int axis = scene.is2D ? 2 : 0; axis < 3; ++axis)
            for (int i = 0; i < parts; ++i) {
                if (s.kind == Shape::Kind::Cylinder && axis != 1) continue;
                auto ring = [&](float n) {
                    const float angle = 6.2831853f * n / parts;
                    return s.axes[(axis + 1) % 3] * std::cos(angle) + s.axes[(axis + 2) % 3] * std::sin(angle);
                };
                const glm::vec3 a = s.center + ring(float(i)) * s.radius, b = s.center + ring(i + 1.f) * s.radius;
                const float end = glm::dot(ring(i + .5f), s.axes[1]) < -1e-3f ? -1.f : 1.f;
                lines.emplace_back(a + s.spine * end, b + s.spine * end);
                if (axis == 1 && s.spine != glm::vec3(0)) lines.emplace_back(a - s.spine, b - s.spine);
            }
        if (s.spine != glm::vec3(0))
            for (int axis = 0; axis < (scene.is2D ? 1 : 3); axis += 2)
                for (const float side : {-s.radius, s.radius})
                    lines.emplace_back(s.center + s.axes[axis] * side - s.spine, s.center + s.axes[axis] * side + s.spine);
    }
    return lines;
}

void Physics::prepare(Scene& scene) {
    scene.forEach<RigidBodyComponent>([](Entity& e, RigidBodyComponent& body) {
        const glm::vec3 position = e.worldPosition();
        if (body.turned && body.tumble && !body.kinematic && e.transform().rotation == body.shownRotation)
            e.transform().rotation = body.currentRotation;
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
        if (body.turned && body.tumble && !body.kinematic && e.transform().rotation == body.currentRotation) {
            // eulerFrom has already picked the equivalent angles nearest to the previous step.
            body.shownRotation = glm::mix(body.previousRotation, body.currentRotation, alpha);
            e.transform().rotation = body.shownRotation;
        } else body.turned = false;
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
        if (!c.tumble || c.kinematic || !c.grounded || (c.sleeping &&
            (c.velocity != glm::vec3(0) || c.angularVelocity != glm::vec3(0) ||
             e.worldPosition() != c.current || e.transform().rotation != c.currentRotation))) {
            c.quietTime = 0;
            c.sleeping = false;
        }
        bodyOf[&e] = static_cast<int>(bodies.size());
        bodies.push_back({&e, &c, e.worldPosition(), velocity, c.kinematic ? 0 : 1 / std::max(c.mass, .001f), acceleration});
    });
    // A collider moves with the nearest body above it.
    auto bodyAbove = [&](const Entity* e) {
        for (; e; e = e->parent())
            if (auto it = bodyOf.find(e); it != bodyOf.end()) return it->second;
        return -1;
    };
    std::vector<Walker> walkers;
    for (size_t i = 0; i < bodies.size(); ++i) {
        RigidBodyComponent& c = *bodies[i].component;
        const auto* character = bodies[i].entity->get<CharacterComponent>();
        const bool stood = std::exchange(c.grounded, false);
        const Entity* ground = scene.findByUuid(std::exchange(c.ground, 0));
        c.groundVelocity = c.groundNormal = glm::vec3(0);
        if (!character || c.kinematic || pull == 0) continue;
        Walker w{static_cast<int>(i)};
        w.lift = std::max(character->stepHeight, 0.f);
        w.level = std::cos(glm::radians(std::clamp(character->maxSlope, 0.f, 89.f)));
        Body& body = bodies[i];
        // Standing, its velocity is relative to the ground.
        if (const int g = stood ? bodyAbove(ground) : -1; g >= 0) w.carried = bodies[g].component->velocity;
        w.walking = stood && glm::dot(c.velocity, up) < .1f;
        if (w.walking) {
            // Weight would only pull it down the slope it stands on.
            body.velocity -= up * glm::dot(body.velocity, up);
            body.pull = glm::vec3(0);
        }
        w.wish = body.velocity - up * glm::dot(body.velocity, up);
        w.ahead = glm::length(w.wish) * dt * std::sqrt(1 - w.level * w.level) / w.level;
        w.reach = w.walking ? w.lift + w.ahead : 0;
        body.velocity += w.carried;
        body.walker = static_cast<int>(walkers.size());
        walkers.push_back(w);
    }
    forEachCollider(scene, [&](const Placed& placed) {
        Item item{&placed.entity, &placed.collider, bodyAbove(&placed.entity), placed.shape, {}, placed.mesh, placed.world};
        // Bodies can be pushed faster than they started, so leave some room.
        glm::vec3 room(.05f);
        if (item.body >= 0) {
            Body& body = bodies[item.body];
            if (!flat && body.component->tumble && body.inverseMass && !body.entity->has<CharacterComponent>() &&
                !item.collider->trigger && !item.mesh) {
                const float volume = propertiesOf(item.shape).volume;
                body.volume += volume;
                body.center += volume * item.shape.center;
                const float reach = glm::length(item.shape.center - body.position) + glm::length(item.shape.bounds().hi - item.shape.center);
                room += reach * std::min(2.f, glm::length(body.component->angularVelocity) * dt);
            }
            room += glm::abs(body.velocity) * dt * 1.5f;
            if (body.walker >= 0 && !item.mesh && !placed.collider.trigger) {
                Walker& w = walkers[body.walker];
                room += glm::abs(up) * (w.lift + w.reach);
                if (w.item < 0 || item.entity == body.entity) {
                    w.item = static_cast<int>(items.size());
                    if (item.shape.kind == Shape::Kind::Round) item.shape.spine = up * glm::length(item.shape.spine);
                    w.raised = raised(item.shape, up, w.lift);
                    w.lift = 2 * glm::dot(w.raised.center - item.shape.center, up);
                }
            }
        }
        item.box = item.shape.bounds();
        if (flat) item.box.lo.z = item.box.hi.z = 0;
        item.box.lo -= room;
        item.box.hi += room;
        items.push_back(item);
    });

    for (auto& b : bodies)
        if (b.spins()) b.center /= b.volume;
    for (const auto& item : items) {
        if (item.body < 0 || item.collider->trigger || item.mesh) continue;
        Body& b = bodies[item.body];
        if (!b.spins()) continue;
        const auto [volume, inertia] = propertiesOf(item.shape);
        const glm::vec3 r = item.shape.center - b.center;
        glm::mat3 axes = item.shape.axes;
        for (int k = 0; k < 3; ++k) axes[k] *= inertia[k];
        // Parallel axis theorem, relative to the combined center of mass.
        b.inverseInertia += (axes * glm::transpose(item.shape.axes) + glm::mat3(glm::dot(r,r)) -
                             glm::outerProduct(r,r)) * (volume / b.volume / b.inverseMass);
    }
    for (auto& b : bodies)
        if (b.spins()) {
            b.inverseInertia = glm::inverse(b.inverseInertia);
            b.component->angularVelocity /= 1 + std::max(b.component->damping, 0.f) * dt;
        }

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
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return items[a].box.lo.x < items[b].box.lo.x; });
    struct Pair {
        int a, b;
        bool trigger;
        float bounce = 0, speed = 0;
        bool met = false; // touched at any point of this step
        glm::vec3 normal{0};
        float time = 0;
        int walker = -1;    // a character against something it cannot move
        bool steps = false; // whose lowest part passes, to climb it
    };
    std::vector<Pair> pairs, meshes;
    // Through a portal, a body does not touch the wall or anything behind it.
    auto behindPortal = [&](const Item& through, const Item& other) {
        if (through.opening < 0) return false;
        const Opening& o = openings[through.opening];
        return glm::dot(other.shape.center - o.center, o.normal) + other.shape.extent(o.normal) <= portalGap;
    };
    for (size_t i = 0; i < order.size(); ++i)
        for (size_t k = i + 1; k < order.size() && items[order[k]].box.lo.x <= items[order[i]].box.hi.x; ++k) {
            const int a = std::min(order[i], order[k]), b = std::max(order[i], order[k]);
            const Item &p = items[a], &q = items[b];
            if (p.body == q.body) continue; // both static, or parts of one body
            if (!p.collider->collidesWith(*q.collider)) continue;
            if (!p.box.overlaps(q.box) || (p.mesh && q.mesh)) continue;
            const bool trigger = p.collider->trigger || q.collider->trigger;
            if (p.mesh || q.mesh) meshes.push_back({p.mesh ? b : a, p.mesh ? a : b, trigger});
            else if (!behindPortal(p, q) && !behindPortal(q, p)) pairs.push_back({a, b, trigger});
        }
    std::sort(meshes.begin(), meshes.end(), [](const Pair& x, const Pair& y) { return std::tie(x.a, x.b) < std::tie(y.a, y.b); });
    for (const Pair& pair : meshes) {
        const Item mesh = items[pair.b]; // copies, since the list grows
        const Aabb box = items[pair.a].box;
        forEachTriangle(*mesh.mesh, mesh.world, box, [&](const Shape& shape) {
            Item triangle{mesh.entity, mesh.collider, mesh.body, shape, {}};
            if (behindPortal(items[pair.a], triangle)) return;
            pairs.push_back({pair.a, static_cast<int>(items.size()), pair.trigger});
            items.push_back(triangle);
        });
    }
    // Four blocks stand in for the wall around the opening.
    for (size_t i = 0; i < realItems; ++i) {
        if (items[i].opening < 0 || !items[i].collider->collidesWith(frameCollider)) continue;
        const Opening& o = openings[items[i].opening];
        constexpr float width = 2;
        for (int side = 0; side < 4; ++side) {
            Item frame{o.entry, &frameCollider, -1, {}, {}};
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
    auto walkerOf = [&](int item) {
        const int body = items[item].body, walker = body < 0 ? -1 : bodies[body].walker;
        return walker >= 0 && walkers[walker].item == item ? walker : -1;
    };
    for (Pair& pair : pairs) {
        const bool first = inverseMass(pair.b) == 0;
        pair.walker = pair.trigger || (!first && inverseMass(pair.a) > 0) ? -1 : walkerOf(first ? pair.a : pair.b);
        if (pair.walker < 0) continue;
        // Walls and slopes that are too steep have to stop its feet as well.
        const Walker& w = walkers[pair.walker];
        const Shape &self = items[w.item].shape, &other = items[first ? pair.b : pair.a].shape;
        glm::vec3 face = other.normal;
        if (other.kind != Shape::Kind::Triangle) face = separation(self, other, flat).normal;
        if (other.kind == Shape::Kind::Box) {
            int side = 0;
            for (int i = 1; i < 3; ++i)
                if (std::abs(glm::dot(other.axes[i], face)) > std::abs(glm::dot(other.axes[side], face))) side = i;
            face = other.axes[side];
        }
        const float rise = std::abs(glm::dot(face, up)), top = glm::dot(other.center - self.center, up) + other.extent(up);
        const bool low = top + self.extent(up) <= w.lift + w.ahead + slop;
        pair.steps = rise >= w.level || (low && (rise < .1f || other.kind == Shape::Kind::Round));
    }
    auto shapeIn = [&](const Pair& pair, int item) -> const Shape& {
        return pair.steps && walkers[pair.walker].item == item ? walkers[pair.walker].raised : items[item].shape;
    };
    auto sweepPair = [&](const Pair& pair, const glm::vec3& relative) {
        return sweep(shapeIn(pair, pair.a), shapeIn(pair, pair.b), relative, dt, flat);
    };
    // The normal as the character sees it, away from the other side.
    auto towardsWalker = [&](const Pair& pair, const glm::vec3& normal) {
        return walkers[pair.walker].item == pair.a ? normal : -normal;
    };
    // Is this the edge of a step it cannot climb? `down` is how far below its
    // raised shape it touches.
    auto tooHigh = [&](const Walker& w, const Shape& other, const glm::vec3& n, float down) {
        const float round = w.raised.kind == Shape::Kind::Round ? w.raised.radius * (1 - glm::dot(n, up)) : 0;
        return round - down > w.ahead + .01f && !faces(other, n);
    };
    // Makes a character approach along the normal more slowly by `amount`.
    auto divert = [&](const Pair& pair, const glm::vec3& normal, float amount) {
        const Walker& w = walkers[pair.walker];
        glm::vec3& v = bodies[w.body].velocity;
        const glm::vec3 n = towardsWalker(pair, normal);
        const float rise = glm::dot(n, up), steep = std::sqrt(std::max(1 - rise * rise, 0.f));
        // Ground lifts it and does not make it slide.
        if (rise >= w.level && !(pair.steps && tooHigh(w, items[w.item == pair.a ? pair.b : pair.a].shape, n, 0))) {
            v += up * (amount / rise);
            return;
        }
        if (steep > .1f && (w.walking || rise > 0)) { // walls, also slanted ones, stop it without lifting it
            const glm::vec3 back = (n - up * rise) / steep;
            const float into = -glm::dot(v - velocity(w.item == pair.a ? pair.b : pair.a), back);
            const float stop = w.walking ? amount / steep : std::clamp(into, 0.f, amount / steep);
            v += back * stop;
            amount -= stop * steep;
        }
        v += n * std::max(amount, 0.f);
    };
    auto push = [&](const Pair& pair, const glm::vec3& impulse) {
        if (int i = items[pair.a].body; i >= 0) bodies[i].velocity += impulse * bodies[i].inverseMass;
        if (int i = items[pair.b].body; i >= 0) bodies[i].velocity -= impulse * bodies[i].inverseMass;
    };
    auto rotating = [&](int item) -> Body* {
        const int i = items[item].body;
        return i >= 0 && bodies[i].spins() ? &bodies[i] : nullptr;
    };
    auto solveSpin = [&](const Pair& pair, const Hit& hit, Body* a, Body* b) {
        const glm::vec3 n = hit.normal;
        Shape sa = items[pair.a].shape, sb = items[pair.b].shape;
        const auto va = velocity(pair.a), vb = velocity(pair.b);
        sa.center += va * hit.time;
        sb.center += vb * hit.time;
        // Project the smaller supporting feature onto the other surface.
        auto p = support(sa, -n, a ? a->center + va * hit.time : sb.center);
        auto q = support(sb, n, p);
        p = support(sa, -n, q);
        q = support(sb, n, p);
        const auto ra = a ? p - a->center - va * hit.time : glm::vec3(0);
        const auto rb = b ? q - b->center - vb * hit.time : glm::vec3(0);
        auto relative = [&] {
            auto v = velocity(pair.a) - velocity(pair.b);
            if (a) v += a->spinVelocity(ra);
            if (b) v -= b->spinVelocity(rb);
            return v;
        };
        auto effective = [&](glm::vec3 axis) {
            return inverseMass(pair.a) + inverseMass(pair.b) +
                   (a ? a->angularMass(ra, axis) : 0) + (b ? b->angularMass(rb, axis) : 0);
        };
        auto apply = [&](glm::vec3 impulse) {
            if (a) a->apply(ra, impulse);
            else if (items[pair.a].body >= 0) bodies[items[pair.a].body].velocity += impulse * inverseMass(pair.a);
            if (b) b->apply(rb, -impulse);
            else if (items[pair.b].body >= 0) bodies[items[pair.b].body].velocity -= impulse * inverseMass(pair.b);
        };
        const float wanted = pair.bounce > 0 ? pair.bounce : glm::dot(va - vb, n) * hit.time / dt;
        const float impulse = (wanted - glm::dot(relative(), n)) / effective(n);
        if (impulse <= 0) return false;
        apply(impulse * n);
        const glm::vec3 v = relative(), slide = v - n * glm::dot(v, n);
        const float friction = std::sqrt(std::max(0.f, items[pair.a].collider->friction) *
                                         std::max(0.f, items[pair.b].collider->friction));
        if (const float speed = glm::length(slide); speed > still && friction > 0) {
            const auto tangent = slide / speed;
            apply(-tangent * std::min(friction * impulse, speed / effective(tangent)));
        }
        return true;
    };
    auto test = [&](Pair& pair) {
        const Hit hit = sweepPair(pair, velocity(pair.a) - velocity(pair.b));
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
            const Hit hit = sweepPair(pair, velocity(pair.a) - velocity(pair.b));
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
            if (rotating(pair->a) || rotating(pair->b)) {
                changed |= solveSpin(*pair, hit, rotating(pair->a), rotating(pair->b));
                continue;
            }
            const float mass = inverseMass(pair->a) + inverseMass(pair->b);
            const glm::vec3 relative = velocity(pair->a) - velocity(pair->b);
            const float along = glm::dot(relative, hit.normal);
            // Allow the distance that is left, or bounce back.
            const float wanted = pair->bounce > 0 ? pair->bounce : along * hit.time / dt;
            const float impulse = (wanted - along) / mass;
            if (impulse <= 0) continue;
            if (pair->walker >= 0) { // without friction: the script decides how it stops
                divert(*pair, hit.normal, wanted - along);
                changed = true;
                continue;
            }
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
    for (Pair& pair : pairs) {
        if (pair.trigger || !pair.met) continue;
        if (std::abs(glm::dot(pair.normal, up)) > .6f) standing.push_back(&pair);
        // Ignore the velocity gravity adds every step at a resting contact.
        if (pair.speed > pull * dt + .05f)
            for (int item : {pair.a, pair.b})
                if (int body = items[item].body; body >= 0) bodies[body].struck = true;
    }
    auto lower = [&](const Pair& pair) { return glm::dot(pair.normal, up) > 0 ? pair.b : pair.a; };
    std::stable_sort(standing.begin(), standing.end(), [&](const Pair* x, const Pair* y) {
        return glm::dot(items[lower(*x)].shape.center, up) < glm::dot(items[lower(*y)].shape.center, up);
    });
    auto solid = [&](int item) { return inverseMass(item) == 0 || bodies[items[item].body].supported; };
    for (Pair* pair : standing) {
        const int below = lower(*pair), above = below == pair->a ? pair->b : pair->a;
        if (!solid(below) || inverseMass(above) == 0) continue;
        Body& body = bodies[items[above].body];
        const Hit hit = sweepPair(*pair, velocity(pair->a) - velocity(pair->b));
        if (hit.found) {
            const float along = glm::dot(velocity(pair->a) - velocity(pair->b), hit.normal);
            if (const float change = along * hit.time / dt - along; change > 0) {
                if (pair->walker >= 0) divert(*pair, hit.normal, change);
                else body.velocity += hit.normal * (above == pair->a ? change : -change);
            }
        }
        body.supported = true;
        const int supportBody = items[below].body;
        const bool stationary = supportBody < 0 || bodies[supportBody].component->sleeping;
        if (body.spins() && stationary && std::abs(glm::dot(pair->normal, up)) > .9999f &&
            items[below].collider->friction > 0 && items[above].collider->friction > 0) {
            body.canSleep = true;
            const auto& s = items[above].shape;
            if (s.kind == Shape::Kind::Box)
                for (int k = 0; k < 3; ++k)
                    body.restingSurface |= std::abs(glm::dot(s.axes[k], up)) > .998f;
        }
    }

    // ---- move ---------------------------------------------------------------
    std::vector<glm::vec3> moved(bodies.size());
    for (size_t i = 0; i < bodies.size(); ++i)
        moved[i] = bodies[i].incoming * bodies[i].bouncedAt + bodies[i].velocity * (dt - bodies[i].bouncedAt);
    for (size_t i = 0; i < bodies.size(); ++i) {
        Body& b = bodies[i];
        auto& c = *b.component;
        c.turned = b.spins();
        if (!c.turned) {
            c.quietTime = 0;
            c.sleeping = false;
            continue;
        }
        auto& rotation = b.entity->transform().rotation;
        c.previousRotation = rotation;
        // Keep solving contacts while asleep so loss of support and new
        // impulses wake the body immediately. Measure drift over a whole
        // interval to distinguish rocking on alternate edges from rolling.
        const glm::mat3 pose(b.entity->worldPose());
        const float linear = glm::length(b.velocity);
        float speed = glm::length(c.angularVelocity);
        if (!b.canSleep || b.struck || linear > .15f || speed > 2.5f) {
            c.quietTime = 0;
            c.sleeping = false;
        } else {
            if (c.quietTime == 0) {
                c.restPosition = b.position;
                c.restOrientation = pose;
            }
            bool quiet = glm::length(b.position - c.restPosition) < .006f;
            for (int k = 0; k < 3; ++k)
                quiet &= glm::length(pose[k] - c.restOrientation[k]) < .06f;
            c.quietTime = quiet ? c.quietTime + dt : 0;
            c.sleeping = c.quietTime >= .5f;
            // Static friction resists the residual lateral impulses of a
            // small prop wedged under another, even on a round side.
            const float keep = std::exp(-(linear < .06f ? 48.f : 12.f) * dt);
            b.velocity *= keep;
            moved[i] *= keep;
            c.angularVelocity *= keep;
            speed *= keep;
        }
        // Arrest tiny alternating corner impulses on a nearly flat face.
        // Leave rolling, moving platforms and deliberate sliding alone.
        if (c.sleeping || (!b.struck && b.restingSurface && speed < .2f && linear < .08f)) {
            c.angularVelocity = b.velocity = moved[i] = glm::vec3(0);
        } else if (speed > still) {
            b.turn = glm::mat3_cast(glm::angleAxis(speed * dt, c.angularVelocity / speed));
            const glm::mat3 parent = b.entity->parent() ? glm::mat3(b.entity->parent()->worldPose()) : glm::mat3(1);
            rotation = Transform::eulerFrom(glm::transpose(parent) * b.turn * glm::mat3(b.entity->worldPose()), rotation);
            const auto offset = b.position - b.center;
            moved[i] += b.turn * offset - offset;
        }
        c.currentRotation = c.shownRotation = rotation;
    }
    // Resolve overlap and report contacts with the new orientation.
    for (auto& item : items) {
        if (item.body < 0 || !bodies[item.body].spins()) continue;
        const Body& b = bodies[item.body];
        item.shape.center = b.position + b.turn * (item.shape.center - b.position);
        item.shape.axes = b.turn * item.shape.axes;
        item.shape.spine = b.turn * item.shape.spine;
    }
    auto motion = [&](int item) { return items[item].body < 0 ? glm::vec3(0) : moved[items[item].body]; };
    auto at = [&](Shape s, int item) {
        s.center += motion(item);
        return s;
    };
    // The velocities of a character may not have settled between a slope and a
    // ceiling. It must not leave the level all the same.
    for (const Pair& pair : pairs) {
        if (pair.walker < 0) continue;
        const Hit hit = sweepPair(pair, (motion(pair.a) - motion(pair.b)) / dt);
        const float beyond = -glm::dot(motion(pair.a) - motion(pair.b), hit.normal) * (1 - hit.time / dt);
        if (hit.found && beyond > .02f) moved[walkers[pair.walker].body] *= hit.time / dt;
    }
    // Resolve overlap that velocities cannot explain, such as spawning inside
    // something, a little at a time.
    for (int pass = 0; pass < 4; ++pass)
        for (const Pair& pair : pairs) {
            float a = inverseMass(pair.a), b = inverseMass(pair.b);
            if (pair.trigger || a + b == 0) continue;
            const auto s = separation(at(shapeIn(pair, pair.a), pair.a), at(shapeIn(pair, pair.b), pair.b), flat);
            if (s.distance >= -slop) continue;
            const float tilt = glm::dot(s.normal, up);
            if (tilt > .6f && a > 0 && b > 0 && solid(pair.b)) b = 0;
            if (tilt < -.6f && a > 0 && b > 0 && solid(pair.a)) a = 0;
            const glm::vec3 correction = s.normal * std::min((-s.distance - rest) * .4f, .2f) / (a + b);
            if (int i = items[pair.a].body; i >= 0) moved[i] += correction * a;
            if (int i = items[pair.b].body; i >= 0) moved[i] -= correction * b;
        }

    // ---- characters -----------------------------------------------------------
    // What a body stands on, the most level of several.
    auto stand = [&](int body, int item, const glm::vec3& normal) {
        RigidBodyComponent& c = *bodies[body].component;
        if (c.grounded && glm::dot(c.groundNormal, up) >= glm::dot(normal, up)) return;
        c.grounded = true;
        c.ground = items[item].entity->uuid();
        c.groundNormal = normal;
        c.groundVelocity = velocity(item);
    };
    struct Support {
        Pair* pair;
        glm::vec3 normal;
        float rise, down; // how far below the raised shape
    };
    std::vector<Support> supports;
    for (size_t i = 0; i < walkers.size(); ++i) {
        const Walker& w = walkers[i];
        if (w.item < 0) continue;
        // Lower the raised shape onto whatever is below, up to its real feet
        // or, walking, further down a step or slope.
        const Shape feet = at(w.raised, w.item);
        const float most = w.lift + w.reach + .01f;
        supports.clear();
        for (Pair& pair : pairs) {
            if (pair.walker != static_cast<int>(i) || !pair.steps) continue;
            const int other = w.item == pair.a ? pair.b : pair.a;
            const Hit hit = sweep(feet, at(items[other].shape, other), -up * most, 1, flat);
            if (const float rise = glm::dot(hit.normal, up); hit.found && rise > .15f)
                supports.push_back({&pair, hit.normal, rise, hit.time * most});
        }
        std::stable_sort(supports.begin(), supports.end(), [](const Support& x, const Support& y) { return x.down < y.down; });
        const bool level = std::any_of(supports.begin(), supports.end(), [&](const Support& s) { return s.rise >= w.level; });
        for (const Support& s : supports) {
            const int other = w.item == s.pair->a ? s.pair->b : s.pair->a;
            const Item& ground = items[other];
            // The edge of a step counts while walking up or down it. At a
            // cliff there is no lower ground, so the character falls.
            const bool edge = !ground.frame && !faces(ground.shape, s.normal);
            const float falling = glm::dot(velocity(other) - velocity(w.item), up);
            const bool jumping = !w.walking && falling < -.1f;
            if (jumping && (edge || s.down >= w.lift)) continue; // only a hill that rises faster
            if (s.rise < w.level && !(edge && (level || glm::dot(w.wish, s.normal) < -1e-3f))) continue;
            if ((w.walking || s.rise < w.level) && tooHigh(w, ground.shape, s.normal, s.down)) continue;
            glm::vec3 way = up * (w.lift - s.down);
            if (s.down < w.lift) // no room above to climb: stay where it was
                for (const Pair& pair : pairs) {
                    if (pair.walker != static_cast<int>(i)) continue;
                    const int item = w.item == pair.a ? pair.b : pair.a;
                    const Hit hit = sweep(feet, at(items[item].shape, item), way, 1, flat);
                    if (!hit.found || glm::dot(hit.normal, up) >= -.15f) continue;
                    way = w.carried * dt - moved[w.body];
                    break;
                }
            moved[w.body] += way;
            if (jumping) break;
            if (!s.pair->met) {
                s.pair->met = true;
                s.pair->normal = w.item == s.pair->a ? s.normal : -s.normal;
                s.pair->speed = std::max(falling, 0.f);
            }
            bodies[w.body].velocity += up * falling;
            stand(w.body, other, s.rise >= w.level ? s.normal : up);
            break;
        }
    }

    // ---- report ---------------------------------------------------------------
    std::map<std::pair<uint64_t, uint64_t>, Contact> now;
    for (const Pair& pair : pairs) {
        const auto s = separation(at(items[pair.a].shape, pair.a), at(items[pair.b].shape, pair.b), flat);
        const bool touches = s.distance <= (pair.trigger ? 0 : touchDistance);
        if (!touches && !pair.met) continue;
        const Item &a = items[pair.a], &b = items[pair.b];
        const glm::vec3 normal = pair.met ? pair.normal : s.normal;
        if (!b.frame) { // a mesh or tilemap touches with several parts: keep the hardest contact
            const auto [it, fresh] = now.try_emplace({a.entity->uuid(), b.entity->uuid()}, Contact{pair.trigger, normal, pair.speed});
            if (!fresh && pair.speed > it->second.speed) it->second = {pair.trigger, normal, pair.speed};
        }
        if (pair.trigger || !touches || pair.walker >= 0) continue;
        auto enough = [&](int body) { return bodies[body].walker < 0 ? .6f : walkers[bodies[body].walker].level; };
        if (a.body >= 0 && glm::dot(s.normal, up) > enough(a.body)) stand(a.body, pair.b, s.normal);
        if (b.body >= 0 && glm::dot(s.normal, up) < -enough(b.body)) stand(b.body, pair.a, -s.normal);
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
        if (bodies[i].walker >= 0 && c.grounded) {
            c.velocity -= c.groundVelocity;
            c.velocity -= up * glm::dot(c.velocity, up);
        }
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
            c.velocity = glm::mat3(passage) * bodies[i].velocity;
            // On the level it walks on. Otherwise it flies out.
            c.grounded = c.grounded && std::abs(glm::dot(c.velocity, up)) < .1f;
            c.ground = 0;
            const glm::mat4 out = o.exit->worldPose();
            c.cameOut = glm::vec4(glm::vec3(out[2]), -glm::dot(glm::vec3(out[2]), glm::vec3(out[3])));
            Entity& e = *bodies[i].entity;
            if (!c.keepUpright) e.setWorldMatrix(passage * e.worldMatrix());
            if (c.turned && !c.keepUpright) {
                c.angularVelocity = glm::mat3(passage) * c.angularVelocity;
                c.previousRotation = c.currentRotation = c.shownRotation = e.transform().rotation;
            }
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
