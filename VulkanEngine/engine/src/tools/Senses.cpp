#include "vke/Senses.hpp"

#include "Space.hpp"

#include <map>
#include <stdexcept>

namespace vke {
using namespace space;
namespace {

double round3(float v) { return std::round(double(v) * 1000) / 1000; }

// The pieces of an entity and of everything below it.
std::vector<int> piecesOf(const Space& space, const Entity& e) {
    std::vector<int> out;
    for (size_t i = 0; i < space.pieces.size(); ++i)
        if (const Entity* p = space.pieces[i].entity; p == &e || p->isDescendantOf(e)) out.push_back(int(i));
    return out;
}

Aabb boxOf(const Space& space, const std::vector<int>& pieces, const Entity& e) {
    Aabb box;
    for (const int i : pieces) box.add(space.pieces[i].shape.bounds());
    if (pieces.empty()) box.add(e.worldPosition()); // a light, a camera, an empty one
    return box;
}

std::string words(const glm::vec3& d) {
    std::string out;
    constexpr const char* names[3][2] = {{"right (+x)", "left (-x)"}, {"up", "down"}, {"back (+z)", "forward (-z)"}};
    for (int i = 0; i < 3; ++i) {
        if (std::abs(d[i]) < .01f) continue;
        char text[64];
        std::snprintf(text, sizeof text, "%s%.2f %s", out.empty() ? "" : ", ", std::abs(d[i]), names[i][d[i] < 0]);
        out += text;
    }
    return out.empty() ? "the same place" : out;
}

json distance(const Space& space, const json& question) {
    const json& names = question.at("entities");
    if (!names.is_array() || names.size() != 2) throw std::runtime_error("Distance needs two entities.");
    Entity &a = select(space.scene, names[0]), &b = select(space.scene, names[1]);
    const auto first = piecesOf(space, a), second = piecesOf(space, b);
    const Aabb boxA = boxOf(space, first, a), boxB = boxOf(space, second, b);
    const glm::vec3 way = boxB.center() - boxA.center();
    json out{{"from", identity(a)}, {"to", identity(b)}, {"centers", round3(glm::length(way))}, {"offset", vector(way)},
             {"horizontal", round3(glm::length(glm::vec2(way.x, way.z)))}, {"words", words(way)}};
    // The surfaces themselves, unless that would be very many pairs.
    float gap = shapes::infinite;
    if (first.empty() || second.empty() || first.size() * second.size() > 3000000) {
        gap = glm::length(glm::max(glm::vec3(0), glm::max(boxA.lo - boxB.hi, boxB.lo - boxA.hi)));
        out["gapBetween"] = "bounds";
    } else
        for (const int i : first) {
            const Aabb box = space.pieces[i].shape.bounds();
            for (const int k : second) {
                const Aabb other = space.pieces[k].shape.bounds();
                const glm::vec3 apart = glm::max(glm::vec3(0), glm::max(box.lo - other.hi, other.lo - box.hi));
                if (glm::length(apart) < gap) gap = std::min(gap, space::gap(space.pieces[i].shape, space.pieces[k].shape));
            }
        }
    out["gap"] = round3(gap);
    const auto hit = space.look(boxA.center(), way, glm::length(way), [&](const Piece& p) {
        return p.entity == &a || p.entity == &b || p.entity->isDescendantOf(a) || p.entity->isDescendantOf(b);
    });
    out["between"] = hit.piece < 0 ? json(nullptr) : identity(*space.pieces[hit.piece].entity);
    return out;
}

json size(const Space& space, const json& question) {
    Entity& e = select(space.scene, question.at("entity"));
    const auto pieces = piecesOf(space, e);
    const Aabb box = boxOf(space, pieces, e);
    json out{{"entity", identity(e)}, {"position", vector(e.worldPosition())}, {"size", vector(box.size())},
             {"center", vector(box.center())}, {"min", vector(box.lo)}, {"max", vector(box.hi)}};
    Aabb drawn, solid;
    for (const int i : pieces) (space.pieces[i].solid ? solid : drawn).add(space.pieces[i].shape.bounds());
    if (!drawn.empty() && !solid.empty()) {
        out["drawnSize"] = vector(drawn.size());
        out["colliderSize"] = vector(solid.size());
    } else out["note"] = !drawn.empty() ? "a mesh but no collider" : !solid.empty() ? "a collider but no mesh" : "neither a mesh nor a collider";
    return out;
}

json below(const Space& space, const json& question) {
    const json& subject = question.at("entity");
    const Entity* e = nullptr;
    Aabb box;
    json out;
    if (subject.is_array()) {
        box.add({subject.at(0).get<float>(), subject.at(1).get<float>(), subject.at(2).get<float>()});
        out["from"] = subject;
    } else {
        e = &select(space.scene, subject);
        box = boxOf(space, piecesOf(space, *e), *e);
        out["from"] = identity(*e);
    }
    // From a little above its lowest point, at nine places over its base.
    std::map<const Entity*, std::pair<int, float>> found; // rays and smallest gap
    int touching = 0;
    const float lift = std::min(.25f, std::max(box.size().y * .5f, .001f));
    for (int i = 0; i < 9; ++i) {
        const glm::vec3 at = box.center() + box.size() * glm::vec3((i % 3 - 1) * .45f, 0, (i / 3 - 1) * .45f);
        const auto hit = space.look({at.x, box.lo.y + lift, at.z}, {0, -1, 0}, 10000, [&](const Piece& p) {
            return e && (p.entity == e || p.entity->isDescendantOf(*e) || e->isDescendantOf(*p.entity));
        });
        if (hit.piece < 0) continue;
        const float gap = hit.distance - lift;
        auto& entry = found.try_emplace(space.pieces[hit.piece].entity, 0, gap).first->second;
        ++entry.first;
        entry.second = std::min(entry.second, gap);
        touching += gap < .03f;
    }
    out["bottom"] = round3(box.lo.y);
    out["supported"] = std::round(touching / 9. * 100) / 100; // part of its base that rests on something
    out["below"] = json::array();
    std::vector<std::pair<const Entity*, std::pair<int, float>>> sorted(found.begin(), found.end());
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        return a.second.second != b.second.second ? a.second.second < b.second.second : a.first->uuid() < b.first->uuid();
    });
    for (const auto& [entity, entry] : sorted) {
        json item = identity(*entity);
        item["gap"] = round3(entry.second); // negative: it is sunk in
        item["surface"] = round3(box.lo.y - entry.second);
        item["collider"] = std::any_of(space.pieces.begin(), space.pieces.end(),
                                       [&](const Piece& p) { return p.entity == entity && p.solid; });
        out["below"].push_back(std::move(item));
    }
    return out;
}

json visible(const Space& space, const json& question) {
    glm::mat4 eye(1);
    const Entity* self = nullptr;
    const CameraComponent* lens = nullptr;
    json out;
    if (question.contains("entity") && question["entity"].is_array()) {
        const json& at = question["entity"];
        eye[3] = glm::vec4(at.at(0).get<float>(), at.at(1).get<float>(), at.at(2).get<float>(), 1);
        out["from"] = at;
    } else {
        Entity* e = question.contains("entity") ? &select(space.scene, question["entity"]) : space.scene.primaryCamera();
        if (!e) throw std::runtime_error("The scene has no camera. Name an entity or a place.");
        self = e;
        lens = e->get<CameraComponent>();
        eye = e->worldPose();
        if (!lens) eye[3] = glm::vec4(boxOf(space, piecesOf(space, *e), *e).center(), 1);
        while (self->parent()) self = self->parent(); // it does not see itself
        out["from"] = identity(*e);
    }
    out["position"] = vector(eye[3]);
    out["view"] = lens ? "the picture of this camera, 16:9" : "all around";
    const glm::vec3 from = eye[3];
    const glm::mat4 toEye = glm::inverse(eye);
    const float tall = lens ? std::tan(glm::radians(lens->fov) * .5f) : 0;
    json seen = json::array(), hidden = json::array();
    for (const Thing& t : space.things) {
        if (!t.drawn || (self && (t.entity == self || t.entity->isDescendantOf(*self)))) continue;
        int looked = 0, clear = 0;
        glm::vec3 sum(0);
        std::map<uint64_t, std::pair<int, const Entity*>> blockers;
        for (int i = 0; i < 27; ++i) { // corners, edges and middle, a little inside
            const glm::vec3 p = t.box.center() + t.box.size() * .46f * glm::vec3(i % 3 - 1, i / 3 % 3 - 1, i / 9 - 1);
            const glm::vec3 local = toEye * glm::vec4(p, 1);
            if (lens && (local.z > -lens->nearClip || local.z < -lens->farClip || std::abs(local.y) > -local.z * tall ||
                         std::abs(local.x) > -local.z * tall * 16 / 9)) continue;
            ++looked;
            const auto hit = space.look(from, p - from, glm::length(p - from), [&](const Piece& piece) {
                return !piece.drawn || (self && (piece.entity == self || piece.entity->isDescendantOf(*self)));
            });
            if (hit.piece < 0 || &space.things[space.thingOf[hit.piece]] == &t) ++clear, sum += p;
            else {
                auto& b = blockers[space.pieces[hit.piece].entity->uuid()];
                ++b.first, b.second = space.pieces[hit.piece].entity;
            }
        }
        if (!looked) continue;
        json item = identity(*t.entity);
        item["distance"] = round3(glm::length(glm::max(glm::vec3(0), glm::max(t.box.lo - from, from - t.box.hi))));
        if (!clear) {
            const auto most = std::max_element(blockers.begin(), blockers.end(),
                                               [](const auto& a, const auto& b) { return a.second.first < b.second.first; });
            item["behind"] = most->second.second->name;
            hidden.push_back(std::move(item));
            continue;
        }
        const glm::vec3 local = toEye * glm::vec4(sum / float(clear), 1);
        item["seen"] = std::round(clear / 27. * 100) / 100;
        item["right"] = std::round(glm::degrees(std::atan2(local.x, -local.z)));
        item["up"] = std::round(glm::degrees(std::atan2(local.y, glm::length(glm::vec2(local.x, local.z)))));
        seen.push_back(std::move(item));
    }
    auto nearer = [](const json& a, const json& b) { return a["distance"] < b["distance"]; };
    std::stable_sort(seen.begin(), seen.end(), nearer);
    std::stable_sort(hidden.begin(), hidden.end(), nearer);
    out["visible"] = std::move(seen);
    out["hidden"] = std::move(hidden);
    return out;
}

} // namespace

json ask(Scene& scene, const json& question) {
    const auto kind = question.at("ask").get<std::string>();
    if (kind == "level") return checkLevel(scene, question);
    const Space space(scene);
    if (kind == "distance") return distance(space, question);
    if (kind == "size") return size(space, question);
    if (kind == "below") return below(space, question);
    if (kind == "visible") return visible(space, question);
    throw std::runtime_error("Ask for distance, size, below, visible or level.");
}

} // namespace vke
