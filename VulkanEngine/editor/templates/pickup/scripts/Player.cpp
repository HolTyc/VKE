#include <vke/Script.hpp>

// Runs and jumps. The physics engine moves the body, so this only sets its
// velocity, in the fixed step that makes it behave the same on every computer.
class Player : public vke::Script {
public:
    float speed = 5.0f;
    float jump = 9.5f;

    void onStart() override { start = transform().position; }

    void onFixedUpdate(float dt) override {
        auto* body = this->body();
        if (!body) return;
        body->velocity.x = input().axis("move_x") * speed;

        // Forgive a jump that comes a moment after running off an edge.
        jumpTime = body->grounded ? 0.1f : jumpTime - dt;
        if (input().pressed("jump") && jumpTime > 0) {
            body->velocity.y = jump;
            jumpTime = 0;
            audio().play("assets/jump.wav", 0.4f);
        }
        if (transform().position.y < -8) {
            transform().position = start;
            body->velocity = {};
        }
    }

    VKE_SCRIPT(Player, VKE_PROPERTY(speed), VKE_PROPERTY(jump))

private:
    glm::vec3 start{};
    float jumpTime = 0;
};
