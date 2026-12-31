#pragma once

#include <vke/Network.hpp>
#include <vke/Script.hpp>

#include <cmath>

// Spawned by the host, who moves it and decides who has caught it.
class Firefly : public vke::Script {
public:
    vke::EntityRef pond; // assigned by the host at spawn

    void onStart() override {
        home_ = transform().position;
        time_ = vke::random() * 20;
    }

    void onUpdate(float dt) override {
        time_ += dt;
        const float glow = .82f + .18f * std::sin(time_ * 5);
        entity().get<vke::SpriteComponent>()->color.a = glow;
        entity().get<vke::LightComponent>()->intensity = 2.8f * glow; // lights the water, and leaves shadows behind rocks and frogs
        if (mine()) transform().position = home_ + glm::vec3(std::sin(time_ * .9f) * .5f, std::sin(time_ * 1.3f) * .35f, 0);
    }

    void onTriggerEnter(vke::Entity& other) override {
        if (!mine() || other.name != "Frog") return;
        auto* target = pond.get(scene());
        if (!target) return;
        request(*target, "caught " + std::to_string(other.get<vke::NetworkComponent>()->owner));
        scene().destroyEntity(entity().id());
    }

private:
    glm::vec3 home_{0};
    float time_ = 0;
    VKE_SCRIPT(Firefly)
};
