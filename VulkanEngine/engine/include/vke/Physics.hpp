#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace vke {

class Entity;
class Scene;

// Two entities started or stopped touching during a physics step.
struct ContactEvent {
    enum class Type { CollisionEnter, CollisionExit, TriggerEnter, TriggerExit } type;
    uint64_t a, b;    // uuids of the entities that hold the colliders
    glm::vec3 normal; // points from b to a
    float speed;      // how fast they approached each other
};

// A body went through a portal during a physics step.
struct PortalEvent {
    uint64_t body, entry, exit;
};

struct RayHit {
    Entity* entity = nullptr; // null = nothing was hit
    glm::vec3 point{0}, normal{0};
    float distance = 0;
    explicit operator bool() const { return entity != nullptr; }
};

// Moves RigidBodyComponents and keeps ColliderComponents apart, in 2D and 3D.
// Dynamic 3D bodies can opt into contact-driven rotation. Translation is swept,
// so fast bodies do not pass through thin colliders.
//
// GameRuntime drives it. Games that own their loop call step() with a fixed
// dt, and the two functions around it to draw smoothly between steps.
class Physics {
public:
    glm::vec3 gravity{0, -9.81f, 0};

    void step(Scene& scene, float dt);
    // What changed in the last step.
    const std::vector<ContactEvent>& events() const { return events_; }
    const std::vector<PortalEvent>& portalEvents() const { return portalEvents_; }

    // The first solid collider on a line. Triggers do not count, nor does
    // `ignore` with everything below it. Portals do not bend the line: see
    // portalBetween(). Bit N of layerMask selects layer N, independently
    // of the collider's own contact mask.
    static RayHit raycast(Scene& scene, const glm::vec3& origin, const glm::vec3& direction, float distance,
                          const Entity* ignore = nullptr, int layerMask = -1);

    // The collider of an entity as lines in world space, for drawing it.
    static std::vector<std::pair<glm::vec3, glm::vec3>> outline(Scene& scene, Entity& entity);

    // Shows bodies between their last two positions: 0 = previous, 1 = current.
    void interpolate(Scene& scene, float alpha);
    // Undoes interpolate() before the next step. Bodies that a script has
    // moved in the meantime stay where the script put them.
    void prepare(Scene& scene);

    void reset();

private:
    struct Contact {
        bool trigger;
        glm::vec3 normal;
        float speed;
    };
    std::map<std::pair<uint64_t, uint64_t>, Contact> touching_;
    std::vector<ContactEvent> events_;
    std::vector<PortalEvent> portalEvents_;
};

} // namespace vke
