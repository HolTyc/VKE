#pragma once

#include <vke/Script.hpp>

#include <cmath>
#include <initializer_list>
#include <string>

// What the scripts of this game tell each other. Player resets it on start.
namespace game {

struct State {
    glm::vec3 look{};                 // pitch, yaw and a roll that fades, in degrees
    glm::vec3 aim{0, 0, -1};          // from the eye to what the crosshair is on
    bool thirdPerson = false, hasGun = false, carrying = false, grounded = false, onStage = false, dancing = false;
    float speed = 0;                  // along the ground, relative to it
    float moveYaw = 0;                // direction of movement relative to the view, degrees
    float landed = 0;                 // speed of the last landing, consumed by the robot
    bool jumped = false, dizzy = false;
    float sinceShot = 100, energy = 0, phase = 0; // the gun and its strip
    glm::vec3 color{.36f, .95f, .76f};
};
inline State state;

inline constexpr float eyeHeight = 0.9f;
inline glm::vec3 mint{.10f, .95f, .62f}, pink{1.0f, .18f, .50f};

inline glm::mat3 rotation(const glm::vec3& degrees) {
    vke::Transform t;
    t.rotation = degrees;
    return glm::mat3(t.rotationMatrix());
}
inline float wrap(float degrees) { return degrees - 360 * std::round(degrees / 360); }
inline float toward(float dt, float rate) { return 1 - std::exp(-rate * dt); }

template <typename Visit>
void forEachMesh(const vke::Entity& e, Visit&& visit) {
    if (auto* mesh = e.get<vke::MeshRendererComponent>()) visit(e, *mesh);
    for (auto* child : e.children()) forEachMesh(*child, visit);
}

inline bool loose(const vke::Entity& e) {
    const auto* body = e.get<vke::RigidBodyComponent>();
    return body && !body->kinematic;
}

} // namespace game
