#include "Shared.hpp"

// Shows whether a lantern burns. The state is `emitting` of its sparks: the moth sets it, everyone can read it.
class Lantern : public vke::Script {
public:
    vke::EntityRef body, light, flare, ring;

    void onStart() override {
        time_ = vke::random() * 10;
        if (burning()) bright_ = 1, age_ = 10;
    }

    void onUpdate(float dt) override {
        time_ += dt;
        const bool on = burning();
        if (on) age_ += dt;
        bright_ = approach(bright_, on ? 1.f : 0.f, 2.6f, dt);
        const float flicker = 1 + 0.03f * std::sin(time_ * 9.1f) + 0.03f * std::sin(time_ * 13.7f + 1) * std::sin(time_ * 3.3f);
        if (auto* e = body.get(scene()))
            if (auto* a = e->get<vke::SpriteAnimationComponent>()) a->play(on ? "burn" : "out");
        if (auto* e = light.get(scene()))
            if (auto* s = e->get<vke::SpriteComponent>()) s->color.a = std::min(1.f, bright_ * (0.94f * flicker));
        if (auto* e = flare.get(scene())) {
            const float burst = on ? std::max(0.f, 1 - age_ / 0.7f) : 0;    // a short flash when it catches fire
            const float size = (3.4f + 3 * burst) * flicker;
            e->transform().scale = {size, size, 1};
            if (auto* s = e->get<vke::SpriteComponent>()) s->color.a = bright_ * 0.42f + burst * 0.4f;
        }
        if (auto* e = ring.get(scene())) {                                  // and a ring of light that runs outwards
            const float t = std::clamp(age_ / 0.9f, 0.f, 1.f);
            const float size = 1.5f + 6.5f * std::sqrt(t);
            e->transform().scale = {size, size * 0.85f, 1};
            if (auto* s = e->get<vke::SpriteComponent>()) s->color.a = on ? 0.75f * (1 - t) * (1 - t) : 0;
        }
    }

private:
    bool burning() {
        auto* sparks = entity().get<vke::ParticleEmitterComponent>();
        return sparks && sparks->emitting;
    }
    float bright_ = 0, age_ = 0, time_ = 0;

    VKE_SCRIPT(Lantern, VKE_PROPERTY(body), VKE_PROPERTY(light), VKE_PROPERTY(flare), VKE_PROPERTY(ring))
};
