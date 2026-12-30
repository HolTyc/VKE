#include "Shared.hpp"

#include <glm/geometric.hpp>

// Blocks the way out until every lantern of the scene burns.
class Gate : public vke::Script {
public:
    vke::EntityRef doors, glow;

    void onUpdate(float dt) override {
        int all = 0, lit = 0;
        scene().forEach<vke::ParticleEmitterComponent>([&](vke::Entity& e, vke::ParticleEmitterComponent& sparks) {
            if (!isLantern(e)) return;
            ++all;
            lit += sparks.emitting;
        });
        if (!open_ && all > 0 && lit == all) {
            wait_ += dt;
            if (wait_ > 0.7f) {
                open_ = true;
                audio().play("assets/gate.wav", 0.9f);
                if (auto* d = doors.get(scene()))
                    if (auto* a = d->get<vke::SpriteAnimationComponent>()) a->play("open");
                if (auto* c = entity().get<vke::ColliderComponent>()) c->trigger = true;
            }
        }
        time_ += dt;
        shine_ = approach(shine_, open_ ? 1.f : 0.f, 2, dt);
        if (auto* g = glow.get(scene()))
            if (auto* s = g->get<vke::SpriteComponent>()) s->color.a = shine_ * (0.42f + 0.1f * std::sin(time_ * 3));
    }

    void onFixedUpdate(float) override {
        auto* moth = scene().findByName("Moth");
        if (!open_ || !moth || session().get("phase", 0) != phase::Flying) return;
        const glm::vec3 d = moth->worldPosition() - transform().position;
        if (std::abs(d.x) < 1.5f && d.y > -0.3f) {
            session().set("phase", phase::Leaving);
            audio().play("assets/leave.wav", 0.7f);
        }
    }

private:
    bool open_ = false;
    float wait_ = 0, shine_ = 0, time_ = 0;

    VKE_SCRIPT(Gate, VKE_PROPERTY(doors), VKE_PROPERTY(glow))
};
