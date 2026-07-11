#include <vke/Keys.hpp>
#include <vke/Script.hpp>

#include <glm/glm.hpp>

// First-person controller — attach it to the primary camera (this template
// already does). Runs in Play mode: WASD walks, the mouse looks around,
// Shift sprints. The cursor is captured while playing; stopping Play (Esc)
// releases it again. Tune the speeds live in the Inspector.
class PlayerController : public vke::Script {
public:
    float moveSpeed = 4.5f;
    float sprintSpeed = 8.5f;
    float lookSensitivity = 0.12f; // degrees per pixel of mouse movement
    float eyeHeight = 1.7f;

    void onStart() override {
        setCursorCaptured(true);
        first_ = true;
    }

    void onUpdate(float dt) override {
        auto& t = transform();

        // -------- mouse look (yaw + clamped pitch)
        const glm::vec2 mouse = mousePosition();
        if (first_) { // ignore the jump from capturing the cursor
            last_ = mouse;
            first_ = false;
        }
        const glm::vec2 delta = mouse - last_;
        last_ = mouse;
        t.rotation.y -= delta.x * lookSensitivity;
        t.rotation.x = glm::clamp(t.rotation.x - delta.y * lookSensitivity, -89.0f, 89.0f);

        // -------- walking on the ground plane
        glm::vec3 forward = t.forward();
        forward.y = 0.0f;
        glm::vec3 right = t.right();
        right.y = 0.0f;
        if (glm::length(forward) < 0.001f) forward = {0.0f, 0.0f, -1.0f};

        glm::vec3 move{0.0f};
        if (keyDown(vke::Key::W)) move += forward;
        if (keyDown(vke::Key::S)) move -= forward;
        if (keyDown(vke::Key::D)) move += right;
        if (keyDown(vke::Key::A)) move -= right;

        if (glm::length(move) > 0.001f) {
            const float speed = keyDown(vke::Key::LeftShift) ? sprintSpeed : moveSpeed;
            t.position += glm::normalize(move) * speed * dt;
        }
        t.position.y = eyeHeight; // no jumping/physics — stay at eye height
    }

    void onDestroy() override { setCursorCaptured(false); }

private:
    glm::vec2 last_{0.0f};
    bool first_ = true;

    VKE_SCRIPT(PlayerController, VKE_PROPERTY(moveSpeed), VKE_PROPERTY(sprintSpeed),
               VKE_PROPERTY(lookSensitivity), VKE_PROPERTY(eyeHeight))
};
