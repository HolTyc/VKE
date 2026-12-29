#include <vke/Script.hpp>

// Travels back and forth, carrying whatever stands on it. Needs a kinematic
// Rigid Body.
class Lift : public vke::Script {
public:
    glm::vec3 travel{0, 3, 0};
    float seconds = 2.5f;

    void onFixedUpdate(float dt) override {
        if (auto* body = this->body()) body->velocity = travel / seconds * direction;
        time += dt;
        if (time < seconds) return;
        time = 0;
        direction = -direction;
    }

    VKE_SCRIPT(Lift, VKE_PROPERTY(travel), VKE_PROPERTY(seconds))

private:
    float time = 0, direction = 1;
};
