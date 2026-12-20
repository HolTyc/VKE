#include <vke/Keys.hpp>
#include <vke/Script.hpp>

class PlayerController : public vke::Script {
public:
    float speed = 4.0f;

    void onUpdate(float dt) override {
        using namespace vke::Key;
        glm::vec3 direction{0.0f};
        if (keyDown(A) || keyDown(Left))  direction.x -= 1.0f;
        if (keyDown(D) || keyDown(Right)) direction.x += 1.0f;
        if (keyDown(S) || keyDown(Down))  direction.y -= 1.0f;
        if (keyDown(W) || keyDown(Up))    direction.y += 1.0f;
        if (glm::length(direction) > 0.0f)
            transform().position += glm::normalize(direction) * speed * dt;
    }

    VKE_SCRIPT(PlayerController, VKE_PROPERTY(speed))
};
