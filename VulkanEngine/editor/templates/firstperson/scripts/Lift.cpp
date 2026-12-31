#include <vke/Script.hpp>

#include <cmath>

// Goes up and down and waits at both ends. The kinematic Rigid Body carries
// whoever stands on it. The levelHint beside it tells `vke level` the same way.
class Lift : public vke::Script {
public:
    glm::vec3 travel{0, 3, 0};
    float seconds = 2.5f, wait = 1.5f;

    void onStart() override { start_ = transform().position; }

    void onFixedUpdate(float dt) override {
        auto* platform = body();
        if (!platform) return;
        time_ = std::fmod(time_ + dt, 2 * (seconds + wait));
        platform->velocity = (start_ + travel * height() - transform().position) / dt;
    }

private:
    // From 0 below to 1 above.
    float height() const {
        const float down = time_ - wait - seconds - wait;
        if (down > 0) return 1 - down / seconds;
        return std::fmin(std::fmax(time_ - wait, 0.f) / seconds, 1.f);
    }

    glm::vec3 start_{0};
    float time_ = 0;
    VKE_SCRIPT(Lift, VKE_PROPERTY(travel), VKE_PROPERTY(seconds), VKE_PROPERTY(wait))
};
