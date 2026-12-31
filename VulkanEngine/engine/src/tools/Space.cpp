#include "Space.hpp"

#include "../serial/SceneJson.hpp"
#include "vke/Script.hpp"

#include <set>
#include <stdexcept>

namespace vke::space {
using namespace shapes;

namespace {

// A ball that is stretched unevenly is no longer round.
const CollisionMesh& ball() {
    static const CollisionMesh mesh = [] {
        constexpr int rows = 8, columns = 16;
        std::vector<glm::vec3> p;
        std::vector<uint32_t> t;
        for (int r = 0; r <= rows; ++r)
            for (int c = 0; c < columns; ++c) {
                const float a = 3.1415927f * r / rows, b = 6.2831853f * c / columns;
                p.push_back(.5f * glm::vec3(std::sin(a) * std::cos(b), std::cos(a), std::sin(a) * std::sin(b)));
            }
        for (uint32_t r = 0; r < rows; ++r)
            for (uint32_t c = 0; c < columns; ++c) {
                const uint32_t a = r * columns + c, b = r * columns + (c + 1) % columns;
                t.insert(t.end(), {a, a + columns, b, b, a + columns, b + columns});
            }
        return CollisionMesh(p, t);
    }();
    return mesh;
}

bool grouping(const Entity& e) {
    return !e.has<MeshRendererComponent>() && !e.has<SkinnedMeshRendererComponent>() && !e.has<SpriteComponent>() &&
           !e.has<ColliderComponent>() && !e.has<RigidBodyComponent>() && !e.has<ScriptComponent>() && !e.has<PrefabLink>();
}

Entity& whole(Entity& e) {
    Entity* top = &e;
    for (Entity* p = e.parent(); p; p = p->parent())
        if (!grouping(*p)) top = p;
    return *top;
}

} // namespace

Space::Space(Scene& s) : scene(s) {
    auto triangles = [&](Entity& e, const CollisionMesh& mesh, const glm::mat4& world, bool drawn, bool solid) {
        for (int i = 0; i < mesh.triangles(); ++i) {
            glm::vec3 p[3];
            for (int k = 0; k < 3; ++k) p[k] = world * glm::vec4(mesh.corner(i, k), 1);
            if (const Shape t = triangle(p[0], p[1], p[2]); t.normal != glm::vec3(0)) pieces.push_back({t, &e, drawn, solid});
        }
    };
    scene.forEach<Transform>([&](Entity& e, Transform&) {
        if (e.name.starts_with("__")) return;
        const glm::mat4 world = e.worldMatrix(scene.is2D);
        if (std::abs(glm::determinant(glm::mat3(world))) < 1e-9f) return; // hidden by a scale of zero
        std::string model;
        if (const auto* mr = e.get<MeshRendererComponent>()) {
            const glm::vec3 scale = glm::abs(Transform::fromMatrix(world, {}).scale);
            const float widest = std::max({scale.x, scale.y, scale.z});
            Shape s = boxAround(world, glm::vec3(-.5f), glm::vec3(.5f));
            if (mr->meshSource == "primitive:cube") pieces.push_back({s, &e, true, false});
            else if (mr->meshSource == "primitive:plane") {
                s.half.y = 0;
                pieces.push_back({s, &e, true, false});
            } else if (mr->meshSource == "primitive:sphere") {
                if (std::min({scale.x, scale.y, scale.z}) > widest * .99f) {
                    s.kind = Shape::Kind::Round;
                    s.radius = widest * .5f;
                    pieces.push_back({s, &e, true, false});
                } else triangles(e, ball(), world, true, false);
            } else model = mr->meshSource;
        }
        if (const auto* smr = e.get<SkinnedMeshRendererComponent>(); smr && !smr->modelPath.empty()) model = "model:" + smr->modelPath;
        std::string error;
        if (!model.empty())
            if (const auto mesh = loadCollisionMesh(scene, model, error)) triangles(e, *mesh, world, true, false);
        if (e.has<SpriteComponent>()) pieces.push_back({boxAround(world, glm::vec3(-.5f), glm::vec3(.5f)), &e, true, false});
        if (auto* c = e.get<ColliderComponent>(); c && !c->trigger) {
            const Placed placed = place(scene, e, *c);
            if (placed.mesh) triangles(e, *placed.mesh, placed.world, false, true);
            else if (c->shape != ColliderComponent::Shape::Mesh) pieces.push_back({placed.shape, &e, false, true});
        }
    });
    std::vector<Aabb> boxes;
    for (size_t i = 0; i < pieces.size(); ++i) {
        const Piece& p = pieces[i];
        boxes.push_back(p.shape.bounds());
        Entity& top = whole(*p.entity);
        auto it = std::find_if(things.rbegin(), things.rend(), [&](const Thing& t) { return t.entity == &top; });
        if (it == things.rend()) {
            things.push_back({&top, {}, {}});
            it = things.rbegin();
        }
        it->pieces.push_back(int(i));
        it->box.add(boxes.back());
        it->drawn |= p.drawn;
        it->solid |= p.solid;
        thingOf.push_back(int(&*it - things.data()));
    }
    tree = BoxTree(boxes);
    for (Thing& t : things) {
        std::function<void(const Entity&)> visit = [&](const Entity& e) {
            const auto* body = e.get<RigidBodyComponent>();
            t.moves |= body || e.has<ScriptComponent>() || e.has<LevelHintComponent>();
            t.loose |= body && !body->kinematic;
            for (const Entity* child : e.children()) visit(*child);
        };
        visit(*t.entity);
    }
}

int Space::thing(const Entity& e) const {
    for (size_t i = 0; i < things.size(); ++i)
        if (things[i].entity == &e || e.isDescendantOf(*things[i].entity)) return int(i);
    return -1;
}

Space::Look Space::look(const glm::vec3& from, const glm::vec3& direction, float distance,
                        const std::function<bool(const Piece&)>& skip) const {
    Look best;
    best.distance = distance;
    if (direction == glm::vec3(0)) return best;
    const glm::vec3 d = glm::normalize(direction);
    tree.along(from, d, best.distance, [&](int i) {
        float at;
        glm::vec3 normal;
        if (shapes::raycast(pieces[i].shape, from, d, false, at, normal) && at < best.distance && !skip(pieces[i]))
            best = {i, at, from + d * at};
    });
    return best;
}

float gap(const Shape& a, const Shape& b) {
    if (a.kind != Shape::Kind::Triangle || b.kind != Shape::Kind::Triangle) return separation(a, b).distance;
    // Two triangles are closest at an edge of one of them.
    float best = infinite;
    for (const auto& [t, other] : {std::pair{&a, &b}, {&b, &a}})
        for (int i = 0; i < 3; ++i) {
            Shape edge;
            edge.kind = Shape::Kind::Round;
            edge.spine = (t->corner[(i + 1) % 3] - t->corner[i]) * .5f;
            edge.center = t->center + t->corner[i] + edge.spine;
            best = std::min(best, separation(edge, *other).distance);
        }
    return best;
}

bool inside(const Space& space, const Thing& thing, const glm::vec3& point) {
    Shape dot;
    dot.kind = Shape::Kind::Round;
    dot.center = point;
    int up = 0, down = 0;
    for (const int i : thing.pieces) {
        const Shape& s = space.pieces[i].shape;
        if (s.kind != Shape::Kind::Triangle) {
            if (separation(dot, s).distance < 0) return true;
            continue;
        }
        // An odd number of walls above and below means inside a closed mesh.
        float distance;
        glm::vec3 normal;
        const glm::vec3 way = glm::normalize(glm::vec3(.0137f, 1, .0071f));
        up += raycast(s, point, way, false, distance, normal);
        down += raycast(s, point, -way, false, distance, normal);
    }
    return up % 2 && down % 2;
}

json vector(const glm::vec3& v) {
    json out = json::array();
    for (int i = 0; i < 3; ++i) out.push_back(std::round(double(v[i]) * 1000) / 1000);
    return out;
}

json identity(const Entity& e) { return {{"id", scenejson::idText(e.uuid())}, {"name", e.name}}; }

Entity& select(Scene& scene, const json& selector) {
    if (!selector.is_string()) throw std::runtime_error("Name an entity, or give its id.");
    const auto& name = selector.get_ref<const std::string&>();
    Entity* found = scene.findByUuid(scenejson::idFrom(selector));
    std::string ids;
    if (!found) scene.forAll<Transform>([&](Entity& e, Transform&) {
        if (e.name != name) return;
        found = &e;
        ids += (ids.empty() ? "" : ", ") + scenejson::idText(e.uuid());
    });
    if (!found) throw std::runtime_error("No entity named or identified by '" + name + "'.");
    if (ids.size() > 16) throw std::runtime_error("Several entities are named '" + name + "'. Use an id: " + ids);
    if (!found->active()) throw std::runtime_error(found->name + " is switched off, so there is nothing to measure.");
    return *found;
}

} // namespace vke::space
