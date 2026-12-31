#include "Space.hpp"

#include "../scene/NavGrid.hpp"
#include "vke/Script.hpp"

#include <map>
#include <set>
#include <stdexcept>

namespace vke::space {
using namespace shapes;
namespace {

// Closer than this counts as resting on something, or as hanging beside it.
constexpr float contact = .05f, beside = .1f;

std::string text(float v) {
    char out[32];
    std::snprintf(out, sizeof out, "%.2f", v);
    return out;
}

struct Report {
    json issues = json::array(), skipped = json::array(), assumed = json::object();

    json& add(const char* severity, const char* code, const Entity& e, const std::string& message, const std::string& suggestion) {
        issues.push_back({{"severity", severity}, {"code", code}, {"entity", identity(e)}, {"message", message},
                          {"suggestion", suggestion}});
        return issues.back();
    }
};

// Which pairs of things touch or overlap.
std::set<std::pair<int, int>> contacts(const Space& space) {
    std::set<std::pair<int, int>> out;
    for (size_t i = 0; i < space.pieces.size(); ++i) {
        const Shape& s = space.pieces[i].shape;
        Aabb box = s.bounds();
        box.lo -= glm::vec3(beside, contact, beside), box.hi += glm::vec3(beside, contact, beside);
        const int a = space.thingOf[i];
        space.tree.overlapping(box, [&](int k) {
            const int b = space.thingOf[k];
            const std::pair pair(std::min(a, b), std::max(a, b));
            if (k <= int(i) || a == b || out.contains(pair)) return;
            const Aabb own = s.bounds(), other = space.pieces[k].shape.bounds();
            const bool level = own.lo.y < other.hi.y && other.lo.y < own.hi.y;
            if (gap(s, space.pieces[k].shape) <= (level ? beside : contact)) out.insert(pair);
        });
    }
    return out;
}

// ------------------------------------------------------------------ overlaps

void overlaps(const Space& space, const std::set<std::pair<int, int>>& touching, Report& report) {
    for (const auto& [i, k] : touching) {
        const Thing *a = &space.things[i], *b = &space.things[k];
        // Things that scripts move may well start inside a frame or a wall.
        // Loose bodies would be pushed out as soon as the game starts.
        if ((a->moves && !a->loose) || (b->moves && !b->loose)) continue;
        // Decoration without a collider is often let into a wall.
        if (a->solid != b->solid) continue;
        auto volume = [](const Thing& t) { return t.box.size().x * t.box.size().y * t.box.size().z; };
        if (volume(*a) > volume(*b)) std::swap(a, b);
        const glm::vec3 common = glm::min(a->box.hi, b->box.hi) - glm::max(a->box.lo, b->box.lo);
        if (std::min({common.x, common.y, common.z}) < .05f) continue;
        // Sample the smaller one.
        constexpr int n = 9;
        int own = 0, both = 0;
        for (int s = 0; s < n * n * n; ++s) {
            const glm::vec3 at = a->box.lo + a->box.size() * (glm::vec3(s % n, s / n % n, s / n / n) + .5f) / float(n);
            if (!inside(space, *a, at)) continue;
            ++own;
            both += inside(space, *b, at);
        }
        const float part = own ? float(both) / own : 0;
        if (part < (a->solid ? .25f : .9f)) continue; // corners of walls and things let into the floor
        const std::string how = part > .99f && glm::length(a->box.size() - b->box.size()) < .01f ? "is at the same place as " :
                                std::to_string(int(std::round(part * 100))) + "% inside ";
        json& issue = report.add("warning", "overlap", *a->entity, a->entity->name + (how[0] == 'i' ? " " : " is ") + how + b->entity->name + ".",
                                 "Move one of them, or put both below one parent if they belong together.");
        issue["other"] = identity(*b->entity);
        issue["part"] = std::round(part * 100) / 100;
    }
}

// ---------------------------------------------------------------- the player

struct Player {
    Entity* entity = nullptr;
    NavShape shape;
    float speed = 5, jump = 1, gravity = 9.81f; // jump: height
};

Player findPlayer(Scene& scene, const json& options, Report& report) {
    Player p;
    if (options.contains("player")) p.entity = &select(scene, options["player"]);
    auto pick = [&](auto&& fits) {
        if (!p.entity)
            scene.forEach<Transform>([&](Entity& e, Transform&) {
                if (!p.entity && fits(e)) p.entity = &e;
            });
    };
    pick([](Entity& e) { return e.name == "Player" && e.has<RigidBodyComponent>(); });
    pick([](Entity& e) { return e.has<CharacterComponent>() && !e.has<NavAgentComponent>(); });
    pick([](Entity& e) { return e.name.starts_with("Player"); });
    if (!p.entity) return p;
    auto* collider = p.entity->get<ColliderComponent>();
    if (collider && !collider->trigger) p.shape = Navigation::shapeOf(scene, *p.entity);
    p.gravity = std::max(options.value("gravity", p.gravity), .01f);
    // Scripts usually call them that. The jump is a speed upwards there.
    if (const auto* scripts = p.entity->get<ScriptComponent>())
        for (const auto& slot : scripts->slots)
            for (const auto& [name, value] : slot.props) {
                const auto* number = std::get_if<float>(&value);
                const auto* whole = std::get_if<int>(&value);
                const float v = number ? *number : whole ? float(*whole) : 0;
                if (v > 0 && (name == "speed" || name == "moveSpeed")) p.speed = v;
                if (v > 0 && (name == "jump" || name == "jumpSpeed")) p.jump = v * v / (2 * p.gravity);
            }
    p.speed = options.value("speed", p.speed);
    p.jump = options.value("jump", p.jump);
    auto round = [](float v) { return std::round(double(v) * 100) / 100; };
    report.assumed = {{"player", identity(*p.entity)}, {"speed", round(p.speed)}, {"jumpHeight", round(p.jump)}, {"gravity", round(p.gravity)},
                      {"radius", round(p.shape.radius)}, {"height", round(p.shape.height)},
                      {"stepHeight", round(p.shape.stepHeight)}, {"maxSlope", round(p.shape.maxSlope)}};
    return p;
}

// All the ground of a level, in regions that are connected on foot.
struct Ground {
    NavGrid& grid;
    std::vector<int> places;  // all of them
    std::map<int, int> region; // place -> region
    std::vector<std::vector<int>> regions;
    std::vector<bool> reached;

    explicit Ground(NavGrid& g) : grid(g) {
        const Aabb box = grid.solids.tree.bounds();
        const auto index = [&](float v) { return int(std::floor(v / grid.cell)); };
        for (int x = index(box.lo.x); x <= index(box.hi.x); ++x)
            for (int z = index(box.lo.z); z <= index(box.hi.z); ++z) {
                const auto [first, count] = grid.column(x, z);
                for (int i = first; i < first + count; ++i) places.push_back(i);
            }
        for (const int start : places) {
            if (region.contains(start)) continue;
            const int number = int(regions.size());
            regions.push_back({start});
            region[start] = number;
            for (size_t i = 0; i < regions[number].size(); ++i) {
                const int* next = grid.neighbours(regions[number][i]);
                for (int k = 0; k < 8; ++k)
                    if (next[k] >= 0 && region.try_emplace(next[k], number).second) regions[number].push_back(next[k]);
            }
        }
        reached.assign(regions.size(), false);
    }
    bool isReached(int place) const { return reached[region.at(place)]; }
};

// How far somebody flies who jumps to a place that is `up` higher.
float flight(const Player& p, float up) {
    const float rest = p.jump - up;
    if (rest < 0) return 0;
    return p.speed * (std::sqrt(2 * p.jump / p.gravity) + std::sqrt(2 * std::min(rest, 20.f) / p.gravity));
}

bool canJump(NavGrid& grid, const Player& p, const glm::vec3& a, const glm::vec3& b) {
    const Shape body = grid.body(a + glm::vec3(0, .02f, 0));
    const float up = b.y - a.y;
    for (const float height : {std::max(up, 0.f) + .1f, p.jump}) {
        const glm::vec3 rise(0, std::max(height, up + .02f), 0), across(b.x - a.x, 0, b.z - a.z);
        Shape s = body;
        if (grid.solids.sweep(s, rise) < 1) continue;
        s.center += rise;
        if (grid.solids.sweep(s, across) < 1) continue;
        s.center += across;
        if (grid.solids.sweep(s, {0, up - rise.y + .02f, 0}) > .98f) return true;
    }
    return false;
}

// Something that scripts move along a line and back, see LevelHintComponent.
struct Lift {
    Entity* entity;
    glm::vec3 way;             // in the world, from its place in the scene
    std::vector<Aabb> floors;  // its colliders, at that place
    std::set<int> on, off;     // regions from which one gets on, and to which one gets off
    bool arrives = false;      // there is ground at the far end
};

// Finds the ground beside the whole way of a lift.
void ride(Ground& ground, const Player& p, Lift& lift) {
    NavGrid& grid = ground.grid;
    const float radius = p.shape.radius;
    const auto index = [&](float v) { return int(std::floor(v / grid.cell)); };
    const auto passes = [&](const glm::vec3& a, const glm::vec3& b) {
        const float far = glm::length(glm::vec2(b.x - a.x, b.z - a.z)), up = b.y - a.y;
        const float step = std::abs(up) <= p.shape.stepHeight + .02f ? 2 * radius + grid.cell : 0;
        return far - grid.cell <= std::max(flight(p, up - p.shape.stepHeight * .5f), step) && canJump(grid, p, a, b);
    };
    const float most = std::max(flight(p, 0), 2 * radius) + 2 * grid.cell;
    const int stops = std::clamp(int(std::ceil(glm::length(lift.way) / .25f)), 1, 1000);
    for (int stop = 0; stop <= stops; ++stop)
        for (Aabb floor : lift.floors) {
            const glm::vec3 moved = lift.way * (float(stop) / float(stops));
            floor.lo += moved, floor.hi += moved;
            if (std::min(floor.size().x, floor.size().z) < 2 * radius) continue; // a railing
            for (int x = index(floor.lo.x - most); x <= index(floor.hi.x + most); ++x)
                for (int z = index(floor.lo.z - most); z <= index(floor.hi.z + most); ++z) {
                    const auto [first, count] = grid.column(x, z);
                    for (int i = first; i < first + count; ++i) {
                        const auto region = ground.region.find(i);
                        if (region == ground.region.end()) continue;
                        const bool known = lift.on.contains(region->second) && lift.off.contains(region->second);
                        if (known && (lift.arrives || stop < stops)) continue;
                        if (grid.neighbours(i), !grid.place(i).rim) continue;
                        const glm::vec3 beside = grid.position(i);
                        if (std::abs(beside.y - floor.hi.y) > p.shape.height + p.jump) continue;
                        // Where a rider stands who wants to go there.
                        const glm::vec3 aboard(std::clamp(beside.x, floor.lo.x + radius, floor.hi.x - radius), floor.hi.y,
                                               std::clamp(beside.z, floor.lo.z + radius, floor.hi.z - radius));
                        if (passes(aboard, beside)) {
                            lift.off.insert(region->second);
                            const float drop = std::abs(beside.y - floor.hi.y);
                            lift.arrives |= stop == stops && drop <= std::max(p.jump, p.shape.stepHeight) + .05f;
                        }
                        if (passes(beside, aboard)) lift.on.insert(region->second);
                    }
                }
        }
}

// Marks what can be reached from a region, and returns for every other region
// the closest two places between them.
using Closest = std::map<int, std::pair<int, int>>;
Closest spread(Ground& ground, const Player& p, int start, const std::vector<Lift>& lifts) {
    NavGrid& grid = ground.grid;
    constexpr float bucket = 1;
    std::map<std::pair<int, int>, std::vector<int>> rims;
    const auto key = [&](const glm::vec3& v) { return std::pair(int(std::floor(v.x / bucket)), int(std::floor(v.z / bucket))); };
    for (const int i : ground.places)
        if (grid.neighbours(i), grid.place(i).rim) rims[key(grid.position(i))].push_back(i);
    Closest closest;
    std::map<int, float> distances;
    std::vector<int> open;
    const auto arrive = [&](int region) {
        if (ground.reached[region]) return;
        ground.reached[region] = true;
        open.push_back(region);
    };
    arrive(start);
    const float most = flight(p, -20) + grid.cell;
    for (size_t n = 0; n < open.size(); ++n) {
        for (const Lift& lift : lifts)
            if (lift.on.contains(open[n]))
                for (const int region : lift.off) arrive(region);
        for (const int from : ground.regions[open[n]]) {
            if (!grid.place(from).rim) continue;
            const glm::vec3 a = grid.position(from);
            const auto [x, z] = key(a);
            const int reach = int(std::ceil(most / bucket)) + 1;
            for (int i = -reach; i <= reach; ++i)
                for (int k = -reach; k <= reach; ++k) {
                    const auto it = rims.find({x + i, z + k});
                    if (it == rims.end()) continue;
                    for (const int to : it->second) {
                        const int region = ground.region.at(to);
                        if (ground.reached[region]) continue;
                        const glm::vec3 b = grid.position(to);
                        const float far = glm::length(glm::vec2(b.x - a.x, b.z - a.z));
                        // Places are half a cell away from the real edge, on both sides.
                        const float allowed = flight(p, b.y - a.y - grid.shape.stepHeight * .5f);
                        if (allowed > 0 && far - grid.cell <= allowed && canJump(grid, p, a, b)) {
                            arrive(region);
                            continue;
                        }
                        const float cost = far + 2 * std::max(b.y - a.y, 0.f);
                        const auto [entry, fresh] = distances.try_emplace(region, cost);
                        if (fresh || cost < entry->second) entry->second = cost, closest[region] = {from, to};
                    }
                }
        }
    }
    return closest;
}

void reach(const Space& space, const json& options, Report& report) {
    Scene& scene = space.scene;
    auto skip = [&](const std::string& why) { report.skipped.push_back("Reachable places: " + why); };
    const Player player = findPlayer(scene, options, report);
    if (!player.entity) return skip("no entity looks like the player. Name one with player.");
    bool portals = false;
    scene.forEach<PortalComponent>([&](Entity&, PortalComponent&) { portals = true; });
    if (portals) return skip("the scene has portals, which can lead anywhere.");

    // Lifts and doors count where they are now, unless a hint says more.
    Solids solids;
    std::vector<Aabb> movers;
    std::vector<Lift> lifts;
    std::set<std::string> open;
    std::set<const Entity*> hinted;
    forEachCollider(scene, [&](const Placed& c) {
        if (c.collider.trigger) return;
        for (Entity* e = &c.entity; e; e = e->parent()) {
            const auto* hint = e->get<LevelHintComponent>();
            if (hint) hinted.insert(e);
            if (hint && hint->opens) {
                open.insert(e->name);
                return;
            }
            if (!hint || hint->travel == glm::vec3(0)) continue;
            auto lift = std::find_if(lifts.begin(), lifts.end(), [&](const Lift& l) { return l.entity == e; });
            if (lift == lifts.end()) lift = lifts.insert(lift, {e, glm::mat3(e->parentMatrix()) * hint->travel, {}, {}, {}});
            lift->floors.push_back(c.shape.bounds());
        }
        for (const Entity* e = &c.entity; e; e = e->parent())
            if (const auto* body = e->get<RigidBodyComponent>()) {
                if (!body->kinematic) return;
                movers.push_back(c.shape.bounds());
                break;
            }
        solids.add(c);
    });
    if (!open.empty()) report.assumed["open"] = open;
    scene.forEach<LevelHintComponent>([&](Entity& e, LevelHintComponent&) {
        if (!hinted.contains(&e))
            report.add("warning", "hint", e, "The levelHint of " + e.name + " has no effect, because it has no collider that stops the player.",
                       "Put the hint on the entity with the collider, or on one above it.");
    });
    solids.finish();
    if (solids.shapes.empty()) return skip("nothing has a collider that stands still.");
    NavGrid grid(std::move(solids), player.shape);
    const glm::vec3 size = grid.solids.tree.bounds().size() / grid.cell;
    if (size.x * size.z > 4e6f) return skip("the level is larger than " + std::to_string(int(2000 * grid.cell)) + " units.");
    Ground ground(grid);
    const int start = grid.find(player.entity->worldPosition(), 1 + player.shape.radius);
    if (start < 0) {
        report.add("warning", "player-start", *player.entity, player.entity->name + " does not start on ground it can stand on.",
                   "Put it on a surface with a collider, and check its own collider.");
        return;
    }
    for (Lift& lift : lifts) {
        ride(ground, player, lift);
        report.assumed["lifts"].push_back(lift.entity->name);
        if (lift.arrives) continue;
        const glm::vec3 to = lift.entity->worldPosition() + lift.way;
        json& issue = report.add("warning", "lift", *lift.entity, lift.entity->name + " leads nowhere. There is no ground beside it at " +
                                     text(to.x) + ", " + text(to.y) + ", " + text(to.z) + ".",
                                 "Correct levelHint.travel, the way from its place in the scene.");
        issue["position"] = vector(to);
    }
    const Closest closest = spread(ground, player, ground.region.at(start), lifts);

    // What the player should touch.
    float lowest = infinite;
    for (const int i : ground.places)
        if (ground.isReached(i)) lowest = std::min(lowest, grid.position(i).y);
    std::set<int> told;
    scene.forEach<ColliderComponent>([&](Entity& e, ColliderComponent& c) {
        if (!c.trigger || e.isDescendantOf(*player.entity)) return;
        for (const Entity* p = &e; p; p = p->parent())
            if (const auto* body = p->get<RigidBodyComponent>(); body && !body->kinematic) return;
        const Aabb box = place(scene, e, c).shape.bounds();
        if (box.hi.y < lowest) return; // catches whoever falls
        int near = -1;
        for (const int i : ground.places) {
            const glm::vec3 p = grid.position(i);
            const glm::vec2 off = glm::max(glm::vec2(0), glm::max(glm::vec2(box.lo.x - p.x, box.lo.z - p.z), glm::vec2(p.x - box.hi.x, p.z - box.hi.z)));
            if (glm::length(off) > player.shape.radius + grid.cell || box.lo.y > p.y + player.shape.height + player.jump || box.hi.y < p.y) continue;
            if (ground.isReached(i)) return;
            near = i;
        }
        if (near >= 0) told.insert(ground.region.at(near));
        json& issue = report.add("warning", "unreachable", e, "The player cannot reach the trigger " + e.name + ".",
                                 near < 0 ? "Put it where somebody can walk or jump to." :
                                            "Add a way there, or give the right speed and jump. If a script opens or moves something on the way, "
                                            "add a levelHint to that.");
        issue["position"] = vector(box.center());
    });

    // Ground that looks like a place to go to: large enough, and seen from
    // where the player can be. Tops of walls and roofs are neither.
    std::vector<glm::vec3> eyes;
    size_t all = 0, count = 0;
    for (const int i : ground.places) all += ground.isReached(i);
    for (const int i : ground.places)
        if (ground.isReached(i) && count++ % std::max<size_t>(1, all / 400) == 0)
            eyes.push_back(grid.position(i) + glm::vec3(0, player.shape.height * .9f, 0));
    for (size_t r = 0; r < ground.regions.size(); ++r) {
        const auto& region = ground.regions[r];
        if (ground.reached[r] || region.size() * grid.cell * grid.cell < 2) continue;
        // How far each place is from the rim, in cells.
        std::map<int, int> depth;
        std::vector<int> ring;
        for (const int i : region)
            if (grid.place(i).rim) depth[i] = 0, ring.push_back(i);
        for (size_t i = 0; i < ring.size(); ++i) {
            const int* next = grid.neighbours(ring[i]);
            for (int k = 0; k < 4; ++k)
                if (next[k] >= 0 && depth.try_emplace(next[k], depth[ring[i]] + 1).second) ring.push_back(next[k]);
        }
        const int inner = depth.empty() ? region.front() : ring.back();
        if (!depth.empty() && (depth[inner] + .5f) * grid.cell < .7f) continue;
        bool seen = false;
        for (size_t i = 0; i < 12 && !seen; ++i) {
            const glm::vec3 p = grid.position(i ? region[i * region.size() / 12] : inner) + glm::vec3(0, .5f, 0);
            for (const glm::vec3& eye : eyes) {
                const auto hit = space.look(eye, p - eye, glm::length(p - eye), [&](const Piece& piece) {
                    return space.things[space.thingOf[&piece - space.pieces.data()]].moves;
                });
                if (hit.piece < 0) { seen = true; break; }
            }
        }
        if (!seen) continue;
        const glm::vec3 middle = grid.position(inner);
        const auto owner = space.look(middle + glm::vec3(0, .05f, 0), {0, -1, 0}, 1, [](const Piece& p) { return !p.solid; });
        if (owner.piece >= 0 && space.things[space.thingOf[owner.piece]].moves) continue; // a lift
        const Entity& e = owner.piece < 0 ? *player.entity : *space.pieces[owner.piece].entity;
        const auto it = closest.find(int(r));
        const bool ferry = std::any_of(movers.begin(), movers.end(), [&](Aabb lift) {
            if (it == closest.end()) return false;
            Aabb between;
            between.add(grid.position(it->second.first));
            between.add(grid.position(it->second.second));
            between.lo -= 3.f, between.hi += 3.f;
            return lift.overlaps(between);
        });
        std::string code = "unreachable", why = "Nothing leads there.";
        json measure;
        if (it != closest.end()) {
            const glm::vec3 a = grid.position(it->second.first), b = grid.position(it->second.second);
            const float wide = std::max(0.f, glm::length(glm::vec2(b.x - a.x, b.z - a.z)) - grid.cell), up = b.y - a.y;
            const float allowed = flight(player, up);
            measure = {{"from", vector(a)}, {"to", vector(b)}, {"gap", std::round(wide * 100) / 100}, {"up", std::round(up * 100) / 100},
                       {"jump", std::round(allowed * 100) / 100}};
            if (up > player.jump) why = "It is " + text(up) + " higher than the nearest place, and a jump gains " + text(player.jump) + ".";
            else if (wide > allowed) code = "gap-too-wide", why = "The gap is " + text(wide) + " wide, and a jump covers " + text(allowed) + ".";
            else why = "Something blocks the way over a gap of " + text(wide) + ".";
        }
        if (told.contains(int(r)) && code == "unreachable") continue; // a trigger there has been reported
        json& issue = report.add(ferry ? "note" : "warning", code.c_str(), e,
                                 "The player cannot reach the ground on " + e.name + ". " + why + (ferry ? " Something that moves may carry them." : ""),
                                 "Add steps, a bridge or a lift, or give the right speed and jump. Describe a lift that scripts move with a levelHint.");
        issue["position"] = vector(middle);
        issue["area"] = std::round(region.size() * grid.cell * grid.cell * 10) / 10;
        if (!measure.is_null()) issue["measure"] = measure;
    }
}

// ------------------------------------------------------------------ floating

void floating(const Space& space, const std::set<std::pair<int, int>>& touching, Report& report) {
    const int count = int(space.things.size());
    std::vector<int> group(count);
    for (int i = 0; i < count; ++i) group[i] = i;
    std::function<int(int)> root = [&](int i) { return group[i] == i ? i : group[i] = root(group[i]); };
    for (const auto& [a, b] : touching) group[root(a)] = root(b);
    std::map<int, std::vector<int>> clusters;
    for (int i = 0; i < count; ++i) clusters[root(i)].push_back(i);

    NavShape person;
    for (const auto& [_, members] : clusters) {
        bool leave = false, solid = false;
        Aabb box;
        for (const int i : members) {
            const Thing& t = space.things[i];
            leave |= t.moves || !t.drawn; // held up by a script or falling, or not to be seen
            solid |= t.solid;
            box.add(t.box);
        }
        if (leave) continue;
        // Look down from the lowest thing.
        const int low = *std::min_element(members.begin(), members.end(), [&](int a, int b) {
            return space.things[a].box.lo.y < space.things[b].box.lo.y;
        });
        const Thing& t = space.things[low];
        Space::Look nearest;
        nearest.distance = infinite;
        for (int i = 0; i < 25; ++i) {
            const glm::vec3 from = t.box.center() + t.box.size() * glm::vec3((i % 5 - 2) * .24f, 0, (i / 5 - 2) * .24f);
            const auto hit = space.look({from.x, t.box.lo.y + .001f, from.z}, {0, -1, 0}, 1000, [&](const Piece& p) {
                return root(space.thingOf[&p - space.pieces.data()]) == root(low);
            });
            if (hit.piece >= 0 && hit.distance < nearest.distance) nearest = hit;
        }
        // The ground of the level has nothing below it. A platform hangs so
        // high that somebody fits below, and is large enough to stand on.
        const glm::vec3 size = box.size();
        const bool platform = solid && std::min(size.x, size.z) >= 2 * person.radius && (nearest.piece < 0 || nearest.distance >= person.height);
        if (platform || (nearest.piece < 0 && std::min(size.x, size.z) > 4)) continue;
        std::string others;
        if (members.size() > 1) others = " with " + std::to_string(members.size() - 1) + " more";
        json& issue = report.add("warning", "floating", *t.entity,
                                 t.entity->name + others + " touches nothing" +
                                     (nearest.piece < 0 ? ", and there is nothing below." :
                                      " and floats " + text(nearest.distance) + " above " + space.pieces[nearest.piece].entity->name + "."),
                                 nearest.piece < 0 ? "Put it on something." : "Lower it by " + text(nearest.distance) + ", or attach it to something.");
        issue["position"] = vector(t.box.center());
        if (nearest.piece >= 0) issue["gap"] = std::round(nearest.distance * 1000) / 1000;
    }
}

} // namespace

json checkLevel(Scene& scene, const json& options) {
    if (scene.is2D) throw std::runtime_error("Level checks work in 3D scenes only.");
    Report report;
    const Space space(scene);
    const auto touching = contacts(space);
    floating(space, touching, report);
    overlaps(space, touching, report);
    reach(space, options, report);
    const bool ok = std::none_of(report.issues.begin(), report.issues.end(), [](const json& i) { return i["severity"] == "warning"; });
    return {{"ok", ok}, {"diagnostics", report.issues}, {"skipped", report.skipped}, {"assumed", report.assumed}};
}

} // namespace vke::space
