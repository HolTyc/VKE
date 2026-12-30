#include <vke/Script.hpp>

#include <algorithm>

// Walks and looks around. It sits on the player, a capsule with a Character
// component, and turns the camera below it. WASD or the left stick walks, the
// mouse or the right stick looks, Shift sprints and Space jumps. Play captures
// the cursor, and stopping releases it.
class PlayerController : public vke::Script {
public:
    float moveSpeed = 4.5f;
    float sprintSpeed = 7.5f;
    float jump = 4.5f;
    float lookSensitivity = 0.12f; // degrees per pixel of mouse movement
    float stickSpeed = 160.0f;     // degrees per second

    void onStart() override {
        setCursorCaptured(true);
        last_ = mousePosition();
    }

    // Everything that moves the body happens in fixed steps.
    void onFixedUpdate(float) override {
        auto* walker = body();
        if (!walker || !walker->grounded) return;
        const float yaw = glm::radians(transform().rotation.y);
        const glm::vec3 forward(-std::sin(yaw), 0, -std::cos(yaw)), right(-forward.z, 0, forward.x);
        glm::vec3 way = forward * input().axis("move_y") + right * input().axis("move_x");
        if (glm::length(way) > 1) way = glm::normalize(way);
        walker->velocity = way * (input().held("sprint") ? sprintSpeed : moveSpeed);
        if (input().pressed("jump")) walker->velocity.y = jump;
    }

    void onUpdate(float dt) override {
        const glm::vec2 mouse = mousePosition(), moved = mouse - last_;
        last_ = mouse;
        transform().rotation.y -= moved.x * lookSensitivity + input().axis("look_x") * stickSpeed * dt;
        for (vke::Entity* child : entity().children())
            if (child->has<vke::CameraComponent>()) {
                float& pitch = child->transform().rotation.x;
                pitch = std::clamp(pitch - moved.y * lookSensitivity + input().axis("look_y") * stickSpeed * dt, -89.f, 89.f);
            }
    }

private:
    glm::vec2 last_{0.0f};

    VKE_SCRIPT(PlayerController, VKE_PROPERTY(moveSpeed), VKE_PROPERTY(sprintSpeed), VKE_PROPERTY(jump),
               VKE_PROPERTY(lookSensitivity), VKE_PROPERTY(stickSpeed))
};
