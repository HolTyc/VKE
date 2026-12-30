#include "Shared.hpp"

#include <glm/geometric.hpp>

// Flies back and forth between its place in the scene and `to`. It slows down before it turns. The moth reacts to the touch.
class Bat : public vke::Script {
public:
    glm::vec3 to{4, 0, 0};      // the other end, in world units
    float speed = 3.2f;
    float start = 0;            // seconds of flight before the garden begins
    vke::EntityRef wings;

    void onStart() override { from_ = transform().position; clock_ = start; }

    void onFixedUpdate(float dt) override {
        auto* b = body();
        if (!b || dt <= 0) return;
        clock_ += dt;
        const glm::vec3 goal = place(clock_);
        b->velocity = (goal - transform().position) / dt;
        b->velocity.z = 0;
    }

    void onUpdate(float dt) override {
        const glm::vec3 ahead = place(clock_ + 0.25f) - place(clock_);
        if (glm::length(ahead) > 0.02f) heading_ = turnTowards(heading_, glm::degrees(std::atan2(-ahead.x, ahead.y)), 7, dt);
        if (auto* w = wings.get(scene())) {
            w->transform().rotation.z = heading_;
            w->transform().position.y = 0.1f * std::sin(clock_ * 5);
        }
    }

private:
    glm::vec3 place(float time) const {
        const glm::vec3 way = to - from_;
        const float round = 2 * std::max(0.1f, glm::length(glm::vec2(way)) / std::max(0.1f, speed));
        const float t = std::fmod(time, round) / round;                 // 0 to 1 for there and back
        const float x = t < 0.5f ? t * 2 : 2 - t * 2;
        const float eased = glm::mix(x, smooth(x), 0.75f);
        glm::vec3 side{-way.y, way.x, 0};                               // out on one side, back on the other: a flat loop
        side = side / std::max(0.1f, glm::length(side)) * 0.35f * std::sin(t * 6.28318f);
        glm::vec3 result = from_ + way * eased + side;
        result.z = 0;
        return result;
    }
    glm::vec3 from_{0};
    float clock_ = 0, heading_ = 0;

    VKE_SCRIPT(Bat, VKE_PROPERTY(to), VKE_PROPERTY(speed), VKE_PROPERTY(start), VKE_PROPERTY(wings))
};
