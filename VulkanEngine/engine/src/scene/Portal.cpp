#include "vke/Portal.hpp"

#include "vke/Scene.hpp"

#include <glm/gtc/constants.hpp>

#include <cmath>

namespace vke {

Entity* portalExit(Scene& scene, const Entity& portal) {
    const auto* here = portal.get<PortalComponent>();
    if (!here || here->open <= 0 || !here->target) return nullptr;
    Entity* exit = scene.findByUuid(here->target);
    const auto* there = exit && exit != &portal ? exit->get<PortalComponent>() : nullptr;
    return there && there->open > 0 ? exit : nullptr;
}

glm::mat4 portalPassage(const Entity& entry, const Entity& exit) {
    const glm::mat4 turn(glm::vec4(-1, 0, 0, 0), glm::vec4(0, 1, 0, 0), glm::vec4(0, 0, -1, 0), glm::vec4(0, 0, 0, 1));
    return exit.worldPose() * turn * glm::inverse(entry.worldPose());
}

Entity* portalBetween(Scene& scene, const glm::vec3& from, const glm::vec3& to) {
    Entity* nearest = nullptr;
    float best = 1;
    for (const auto& e : scene.entities()) {
        const auto* portal = e->get<PortalComponent>();
        if (!portal || !portalExit(scene, *e)) continue;
        const glm::mat4 local = glm::inverse(e->worldPose());
        const glm::vec3 a = local * glm::vec4(from, 1), b = local * glm::vec4(to, 1);
        if (a.z < 0 || b.z >= 0) continue;
        const float t = a.z / (a.z - b.z);
        const glm::vec3 at = glm::mix(a, b, t);
        const glm::vec2 half = portal->size * .5f;
        if (std::abs(at.x) > half.x || std::abs(at.y) > half.y || t > best) continue;
        best = t;
        nearest = e.get();
    }
    return nearest;
}

} // namespace vke
