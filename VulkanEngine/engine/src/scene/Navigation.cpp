#include "NavGrid.hpp"

#include "vke/Trace.hpp"

#include <array>
#include <queue>

namespace vke {
using namespace shapes;

// -------------------------------------------------------------------- solids

void Solids::add(const Placed& c) {
    if (!c.mesh) {
        shapes.push_back(c.shape);
    } else
        for (int i = 0; i < c.mesh->triangles(); ++i) {
            glm::vec3 p[3];
            for (int k = 0; k < 3; ++k) p[k] = c.world * glm::vec4(c.mesh->corner(i, k), 1);
            if (const Shape s = triangle(p[0], p[1], p[2]); s.normal != glm::vec3(0)) shapes.push_back(s);
        }
    owners.resize(shapes.size(), &c.entity);
}

void Solids::finish() {
    std::vector<Aabb> boxes;
    for (const Shape& s : shapes) boxes.push_back(s.bounds());
    tree = BoxTree(boxes);
}

bool Solids::free(const Shape& shape) const {
    bool fits = true;
    tree.overlapping(shape.bounds(), [&](int i) {
        fits = fits && separation(shape, shapes[i]).distance > -2 * slop;
    });
    return fits;
}

float Solids::sweep(const Shape& shape, const glm::vec3& way) const {
    Aabb box = shape.bounds();
    box.add({box.lo + way, box.hi + way});
    float part = 1;
    tree.overlapping(box, [&](int i) {
        if (const Hit hit = shapes::sweep(shape, shapes[i], way, 1); hit.found) part = std::min(part, hit.time);
    });
    return part;
}

Solids staticSolids(Scene& scene) {
    Solids solids;
    forEachCollider(scene, [&](const Placed& c) {
        if (c.collider.trigger) return;
        for (const Entity* e = &c.entity; e; e = e->parent())
            if (e->has<RigidBodyComponent>()) return;
        solids.add(c);
    });
    solids.finish();
    return solids;
}

// ---------------------------------------------------------------------- grid

NavGrid::NavGrid(Solids s, const NavShape& n)
    : shape(n), cell(std::clamp(n.radius * .5f, .05f, 1.f)), solids(std::move(s)) {}

Shape NavGrid::body(const glm::vec3& feet) const {
    Shape s;
    s.kind = Shape::Kind::Round;
    s.radius = shape.radius;
    s.spine.y = std::max(shape.height * .5f - shape.radius, 0.f);
    s.center = feet + glm::vec3(0, s.extent({0, 1, 0}), 0);
    return raised(s, {0, 1, 0}, shape.stepHeight);
}

std::pair<int, int> NavGrid::column(int x, int z) {
    const uint64_t key = uint64_t(uint32_t(x)) << 32 | uint32_t(z);
    if (const auto it = columns_.find(key); it != columns_.end()) return it->second;
    const glm::vec3 top((x + .5f) * cell, solids.tree.bounds().hi.y + 1, (z + .5f) * cell);
    const float level = std::cos(glm::radians(shape.maxSlope));
    std::vector<std::pair<float, glm::vec3>> grounds;
    solids.tree.overlapping({{top.x, -infinite, top.z}, {top.x, infinite, top.z}}, [&](int i) {
        float distance;
        glm::vec3 normal;
        if (raycast(solids.shapes[i], top, {0, -1, 0}, false, distance, normal))
            grounds.emplace_back(top.y - distance, normal);
    });
    std::sort(grounds.begin(), grounds.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : a.second.y > b.second.y;
    });
    const int first = int(places_.size());
    float last = infinite;
    for (const auto& [y, normal] : grounds) {
        const float above = std::exchange(last, y) - y; // to what covers this ground
        if (normal.y < level) continue;
        // On a slope the round end touches beside the middle, and close to a
        // step the edge of the next one holds it up a little.
        const float stand = y + shape.radius * (1 / normal.y - 1);
        for (const float lift : {0.f, .5f, 1.f}) {
            if (above <= std::max(shape.stepHeight * (1 + lift), .01f)) break;
            if (!solids.free(body({top.x, stand + lift * shape.stepHeight, top.z}))) continue;
            places_.push_back({x, z, y, normal, {}});
            break;
        }
    }
    return columns_[key] = {first, int(places_.size()) - first};
}

const int* NavGrid::neighbours(int i) {
    static constexpr int dx[] = {1, -1, 0, 0, 1, 1, -1, -1}, dz[] = {0, 0, 1, -1, 1, -1, 1, -1};
    static constexpr int sides[][2] = {{0, 2}, {0, 3}, {1, 2}, {1, 3}};
    if (places_[i].linked) return places_[i].next;
    const Place here = places_[i];
    int next[8];
    bool rim = false;
    for (int k = 0; k < 8; ++k) {
        next[k] = -1;
        if (k < 4 || (next[sides[k - 4][0]] >= 0 && next[sides[k - 4][1]] >= 0)) {
            const auto [first, count] = column(here.x + dx[k], here.z + dz[k]);
            float best = shape.stepHeight + .02f;
            for (int n = first; n < first + count; ++n) {
                // A slope explains some of the difference. The rest is a step.
                const glm::vec3 slope = here.normal / here.normal.y + places_[n].normal / places_[n].normal.y;
                const float rise = -.5f * cell * (slope.x * dx[k] + slope.z * dz[k]);
                if (const float off = std::abs(places_[n].y - here.y - rise); off < best) best = off, next[k] = n;
            }
        }
        rim |= next[k] < 0;
    }
    Place& p = places_[i]; // column() may have moved it
    std::copy(next, next + 8, p.next);
    p.rim = rim;
    p.linked = true;
    return p.next;
}

int NavGrid::find(const glm::vec3& at, float reach) {
    const int x = int(std::floor(at.x / cell)), z = int(std::floor(at.z / cell));
    for (int ring = 0; ring * cell <= reach + cell; ++ring) {
        int best = -1;
        float nearest = infinite;
        for (int i = -ring; i <= ring; ++i)
            for (int k = -ring; k <= ring; k += std::abs(i) == ring ? 1 : 2 * ring) {
                const auto [first, count] = column(x + i, z + k);
                for (int n = first; n < first + count; ++n) {
                    const glm::vec3 d = at - position(n);
                    if (d.y < -shape.stepHeight - .1f || d.y > shape.height * 1.5f) continue;
                    if (const float far = glm::dot(d, d); far < nearest) nearest = far, best = n;
                }
                if (ring == 0) break;
            }
        if (best >= 0) return best;
    }
    return -1;
}

bool NavGrid::straight(int from, int to, bool rims) {
    const glm::vec3 a = position(from), way = position(to) - a;
    const int steps = std::max(1, int(std::ceil(glm::length(glm::vec2(way.x, way.z)) / cell * 4)));
    int here = from;
    for (int i = 1; i <= steps; ++i) {
        const glm::vec3 p = a + way * (float(i) / steps);
        const int x = int(std::floor(p.x / cell)), z = int(std::floor(p.z / cell));
        if (x == places_[here].x && z == places_[here].z) continue;
        const int* next = neighbours(here);
        int found = -1;
        for (int k = 0; k < 8 && found < 0; ++k)
            if (next[k] >= 0 && places_[next[k]].x == x && places_[next[k]].z == z) found = next[k];
        if (found < 0) return false;
        here = found;
        neighbours(here);
        if (places_[here].rim && !rims) return false;
    }
    return here == to;
}

NavPath NavGrid::path(const glm::vec3& from, const glm::vec3& to) {
    NavPath out;
    out.nearest = from;
    const float reach = 1 + shape.radius;
    const int start = find(from, reach), goal = find(to, reach);
    if (start < 0) out.problem = "The start is not on ground that this size can stand on.";
    else if (goal < 0) out.problem = "The goal is not on ground that this size can stand on.";
    if (!out.problem.empty()) return out;

    // A*. Equal costs are ordered by place, not by when it was first seen.
    struct Open {
        float total, cost;
        int x, z;
        float y;
        int place;
        bool operator<(const Open& o) const {
            return std::tie(o.total, cost, x, z, y) < std::tie(total, o.cost, o.x, o.z, o.y);
        }
    };
    ++search_;
    const glm::vec3 end = position(goal);
    std::priority_queue<Open> open;
    auto visit = [&](int i, int previous, float cost) {
        Place& p = places_[i];
        if (p.search == search_ && (p.done || p.cost <= cost)) return;
        p.search = search_;
        p.done = false;
        p.cost = cost;
        p.from = previous;
        open.push({cost + glm::distance(position(i), end), cost, p.x, p.z, p.y, i});
    };
    visit(start, -1, 0);
    float nearest = infinite;
    int seen = 0, reached = -1;
    constexpr int limit = 1000000;
    while (!open.empty() && reached < 0 && seen < limit) {
        const Open here = open.top();
        open.pop();
        if (places_[here.place].done) continue;
        places_[here.place].done = true;
        ++seen;
        if (const float left = here.total - here.cost; left < nearest) nearest = left, out.nearest = position(here.place);
        if (here.place == goal) reached = goal;
        const std::array<int, 8> next = [&] {
            std::array<int, 8> copy;
            std::copy_n(neighbours(here.place), 8, copy.begin());
            return copy;
        }();
        for (const int n : next) {
            if (n < 0) continue;
            neighbours(n); // to know whether it is at a rim
            visit(n, here.place, here.cost + glm::distance(position(here.place), position(n)) * (places_[n].rim ? 2.f : 1.f));
        }
    }
    if (reached < 0) {
        out.problem = seen < limit ? "No way leads there." : "The goal is too far away.";
        return out;
    }
    std::vector<int> way;
    for (int i = goal; i >= 0; i = places_[i].from) way.push_back(i);
    std::reverse(way.begin(), way.end());
    // Leave out every place that a straight line passes anyway.
    out.found = true;
    out.nearest = end;
    out.points.push_back(position(start));
    for (size_t i = 0; i + 1 < way.size();) {
        size_t far = i + 1;
        bool rims = places_[way[i]].rim || places_[way[far]].rim;
        while (far + 1 < way.size() && straight(way[i], way[far + 1], rims || places_[way[far + 1]].rim))
            rims |= places_[way[++far]].rim;
        out.length += glm::distance(position(way[i]), position(way[far]));
        out.points.push_back(position(way[far]));
        i = far;
    }
    // From and to the exact places, if there is ground right there.
    auto exact = [&](glm::vec3& point, const glm::vec3& wanted) {
        if (std::max(std::abs(wanted.x - point.x), std::abs(wanted.z - point.z)) > cell * .501f) return;
        point.x = wanted.x;
        point.z = wanted.z;
    };
    exact(out.points.front(), from);
    exact(out.points.back(), to);
    return out;
}

// ---------------------------------------------------------------- navigation

namespace {

uint64_t fingerprint(Scene& scene) {
    uint64_t hash = 14695981039346656037ull;
    auto mix = [&](const auto& value) {
        const auto* bytes = reinterpret_cast<const unsigned char*>(&value);
        for (size_t i = 0; i < sizeof(value); ++i) hash = (hash ^ bytes[i]) * 1099511628211ull;
    };
    forEachCollider(scene, [&](const Placed& c) {
        if (c.collider.trigger) return;
        for (const Entity* e = &c.entity; e; e = e->parent())
            if (e->has<RigidBodyComponent>()) return;
        mix(c.world);
        mix(c.shape);
        mix(c.mesh);
    });
    return hash;
}

} // namespace

NavGrid& Navigation::grid(Scene& scene, const NavShape& shape) {
    if (const uint64_t now = fingerprint(scene); now != level_) {
        grids_.clear();
        level_ = now;
    }
    for (const auto& g : grids_)
        if (g->shape == shape) return *g;
    grids_.push_back(std::make_shared<NavGrid>(staticSolids(scene), shape));
    return *grids_.back();
}

NavPath Navigation::find(Scene& scene, const glm::vec3& from, const glm::vec3& to, const NavShape& shape) {
    if (scene.is2D) {
        NavPath none;
        none.problem = "Pathfinding works in 3D scenes only.";
        return none;
    }
    return grid(scene, shape).path(from, to);
}

NavShape Navigation::shapeOf(Scene& scene, Entity& entity) {
    NavShape out;
    out.stepHeight = .05f; // plain bodies stop at steps and slide on slopes
    out.maxSlope = 20;
    if (const auto* c = entity.get<CharacterComponent>()) out.stepHeight = c->stepHeight, out.maxSlope = c->maxSlope;
    if (auto* c = entity.get<ColliderComponent>()) {
        const Shape s = place(scene, entity, *c).shape;
        out.radius = s.kind == Shape::Kind::Round ? s.radius : std::max(s.extent({1, 0, 0}), s.extent({0, 0, 1}));
        out.height = 2 * s.extent({0, 1, 0});
    }
    return out;
}

void Navigation::update(Scene& scene, float dt) {
    // Agents notice a change of the level within half a second.
    if ((sinceCheck_ += dt) >= .5f && !grids_.empty()) {
        sinceCheck_ = 0;
        if (const uint64_t now = fingerprint(scene); now != level_) grids_.clear(), level_ = now;
    }

    using State = NavAgentComponent::State;
    scene.forEach<NavAgentComponent>([&](Entity& e, NavAgentComponent& agent) {
        auto* body = e.get<RigidBodyComponent>();
        const Entity* target = scene.findByUuid(agent.target);
        if (target) agent.destination = target->worldPosition(), agent.going = true;
        else if (agent.target && std::exchange(agent.target, 0)) agent.stop(); // it is gone
        if (!body || !agent.going) {
            if (body && std::exchange(agent.halt, false)) body->velocity.x = body->velocity.z = 0;
            return;
        }
        agent.halt = true;
        auto finish = [&](State state, const char* message) {
            if (agent.state != state) trace("nav", message, &e);
            agent.state = state;
        };
        auto steer = [&](const glm::vec3& way) {
            if (!body->grounded && body->gravityScale != 0) return; // falling
            body->velocity.x = way.x;
            body->velocity.z = way.z;
        };
        const glm::vec3 at = e.worldPosition();
        const NavShape shape = shapeOf(scene, e);
        agent.age += dt;
        const float moved = glm::distance(agent.destination, agent.planned);
        const glm::vec3 left = agent.destination - at;
        const float distance = glm::length(glm::vec2(left.x, left.z));
        const bool close = distance <= agent.stopDistance && std::abs(left.y) < shape.height * .75f;
        if (close && agent.state != State::NoPath) {
            steer({});
            return finish(State::Arrived, "arrived");
        }
        // Follow a target that moves, but do not search all the time.
        const bool stale = moved > std::min(.5f, .1f + distance * .1f) && agent.age > .25f;
        if (!agent.level || stale || agent.level != level_) {
            const NavPath path = find(scene, at, agent.destination, shape);
            agent.level = level_;
            agent.planned = agent.destination;
            agent.age = 0;
            agent.path = path.points;
            agent.corner = 1;
            agent.problem = path.problem;
            if (!path) {
                steer({});
                return finish(State::NoPath, path.problem.c_str());
            }
            agent.state = State::Moving;
        }
        if (agent.state == State::NoPath) return steer({});
        glm::vec2 way(0);
        while (agent.corner < agent.path.size()) {
            const glm::vec3 to = agent.path[agent.corner] - at;
            way = {to.x, to.z};
            const bool last = agent.corner + 1 == agent.path.size();
            if (glm::length(way) > (last ? .05f : std::max(shape.radius * .25f, agent.speed * dt))) break;
            ++agent.corner;
        }
        if (agent.corner >= agent.path.size()) {
            steer({});
            return finish(State::Arrived, "arrived");
        }
        agent.state = State::Moving;
        const float length = glm::length(way);
        way *= std::min(agent.speed, length / dt) / length;
        steer({way.x, 0, way.y});
        if (agent.turnSpeed > 0) {
            float& yaw = e.transform().rotation.y; // forward is -Z
            const float turn = std::remainder(glm::degrees(std::atan2(-way.x, -way.y)) - yaw, 360.f);
            yaw += std::clamp(turn, -agent.turnSpeed * dt, agent.turnSpeed * dt);
        }
    });
}

} // namespace vke
