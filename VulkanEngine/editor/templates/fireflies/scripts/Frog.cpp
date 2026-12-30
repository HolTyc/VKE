#include "Players.hpp"

#include <vke/Network.hpp>
#include <vke/Script.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

// The character of a player. Every computer runs this script for every frog.
// What decides something checks mine() first, the rest only shows.
class Frog : public vke::Script {
public:
    float speed = 3.4f, hop = 9;
    vke::EntityRef ring; // marks your own frog
    bool hopping = false;

    void onStart() override {
        const int player = entity().get<vke::NetworkComponent>()->owner;
        entity().get<vke::SpriteComponent>()->color = kPlayers[player % kSeats].color;
        auto& label = *entity().get<vke::UIComponent>();
        label.text = mine() ? "YOU" : kPlayers[player % kSeats].name;
        label.color = kPlayers[player % kSeats].color;
        vke::log(std::string(kPlayers[player % kSeats].name) + " is in the pond");
        if (auto* marker = ring.get(scene())) marker->get<vke::SpriteComponent>()->color.a = mine() ? .55f : 0;
    }

    void onFixedUpdate(float dt) override {
        if (!mine()) return;
        auto& velocity = body()->velocity;
        const glm::vec3 wish{input().axis("move_x"), input().axis("move_y"), 0};
        rest_ = std::max(rest_ - dt, 0.f);
        dizzy_ = std::max(dizzy_ - dt, 0.f);
        hopping = rest_ > .4f;
        const bool steering = glm::length(wish) > .1f;
        if (steering) facing_ = glm::normalize(wish);
        if (input().pressed("hop") && rest_ == 0) {
            velocity = facing_ * hop;
            rest_ = .65f;
        } else if (!hopping && dizzy_ == 0) {
            velocity = glm::mix(velocity, steering ? facing_ * speed : glm::vec3(0), std::min(1.f, 9 * dt));
        }
        const float angle = glm::degrees(std::atan2(-facing_.x, facing_.y));
        const float turn = std::remainder(angle - transform().rotation.z, 360.f);
        transform().rotation.z += turn * std::min(1.f, 14 * dt);
        const float stretch = hopping ? 1.35f : 1.2f;
        transform().scale += (glm::vec3(stretch, stretch, 1) - transform().scale) * std::min(1.f, 18 * dt);
    }

    void onUpdate(float) override {
        if (hopping && !heard_) audio().play("assets/hop.wav", mine() ? .5f : .25f);
        heard_ = hopping;
    }

    // Another frog moves on the computer of its player, so ask for the push.
    void onCollisionEnter(const vke::Collision& hit) override {
        if (!mine() || !hopping || hit.other.name != "Frog") return;
        const auto push = hit.other.worldPosition() - transform().position;
        request(hit.other, "bump " + std::to_string(push.x) + " " + std::to_string(push.y));
    }

    void onRequest(uint8_t, const std::string& what) override {
        glm::vec3 push{0};
        if (std::sscanf(what.c_str(), "bump %f %f", &push.x, &push.y) != 2 || glm::length(push) < .01f) return;
        body()->velocity = glm::normalize(push) * 8.f;
        dizzy_ = .3f;
    }

private:
    glm::vec3 facing_{0, 1, 0};
    float rest_ = 0, dizzy_ = 0;
    bool heard_ = false;
    VKE_SCRIPT(Frog, VKE_PROPERTY(speed), VKE_PROPERTY(hop), VKE_PROPERTY(ring), VKE_SYNC(hopping))
};
