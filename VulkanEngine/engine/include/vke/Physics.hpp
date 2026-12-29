#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace vke {

class Scene;

// Two entities started or stopped touching during a physics step.
struct ContactEvent {
    enum class Type { CollisionEnter, CollisionExit, TriggerEnter, TriggerExit } type;
    uint64_t a, b;    // uuids of the entities that hold the colliders
    glm::vec3 normal; // points from b to a
    float speed;      // how fast they approached each other
};

// Moves RigidBodyComponents and keeps ColliderComponents apart, in 2D and 3D.
// Bodies move but do not tumble: rotation belongs to scripts. Motion is swept,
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
};

} // namespace vke
