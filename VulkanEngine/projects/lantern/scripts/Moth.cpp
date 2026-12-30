#include "Shared.hpp"

#include <glm/geometric.hpp>

// The player. Flies, loses glow, rests at burning lanterns and lights the others.
class Moth : public vke::Script {
public:
    float speed = 5;            // units per second
    float drain = 13;           // percent of glow per second at full speed
    float hover = 0.35f;        // share of the drain that remains when the moth stays in one place
    float refill = 42;          // percent per second at a burning lantern
    float batBite = 18;         // percent
    float restRadius = 1.5f;
    float touchRadius = 1.15f;
    vke::EntityRef wings, halo, shadow;

    void onStart() override {
        session().set("glow", 1.f);
        session().set("wind", glm::vec3(0));
        session().set("phase", phase::Flying);
    }

    void onFixedUpdate(float dt) override {
        auto* b = body();
        if (!b) return;
        const glm::vec3 wind = session().get("wind", glm::vec3(0));
        session().set("wind", glm::vec3(0));
        const int now = session().get("phase", 0);
        if (now == phase::Faded) {
            flight_ *= std::exp(-3 * dt);
            b->velocity = flight_;
            return;
        }
        if (now == phase::Leaving) {
            flight_ = glm::vec3(approach(flight_.x, 0, 6, dt), 3.5f, 0);
            b->velocity = flight_;
            return;
        }

        glm::vec3 wish{input().axis("move_x"), input().axis("move_y"), 0};
        if (const float length = glm::length(wish); length > 1) wish /= length;
        steering_ = glm::length(wish) > 0.1f;
        const float grip = 1 - std::exp(-(steering_ ? 9.f : 5.f) * dt);
        flight_ += (wish * speed - flight_) * grip;
        knock_ *= std::exp(-5 * dt);
        safe_ = std::max(0.f, safe_ - dt);

        const glm::vec3 here = transform().position;
        vke::Entity* near = nullptr;
        float nearest = 1000;
        scene().forEach<vke::ParticleEmitterComponent>([&](vke::Entity& e, vke::ParticleEmitterComponent&) {
            if (!isLantern(e)) return;
            const float distance = glm::length(glm::vec2(e.worldPosition() - here));
            if (distance < nearest) nearest = distance, near = &e;
        });
        auto* flame = near ? near->get<vke::ParticleEmitterComponent>() : nullptr;   // a burning lantern gives off sparks
        const bool burning = flame && flame->emitting;
        resting_ = burning && nearest < restRadius;
        float glow = session().get("glow", 1.f);

        glm::vec3 pull{0};
        if (resting_) {
            glow += refill / 100 * dt;
            if (!steering_) {   // settles at the lamp, also in the wind
                const glm::vec3 seat = near->worldPosition() + glm::vec3(0, 1.05f, 0);
                pull = (seat - here) * 4.f - wind;
                pull.z = 0;
            }
        } else {
            const float effort = std::min(1.f, glm::length(flight_) / speed);
            glow -= drain / 100 * (hover + (1 - hover) * effort) * dt;
        }

        if (flame && !burning && nearest < touchRadius) {
            if (glow > LanternCost) {
                glow -= LanternCost;
                flame->emitting = true;
                audio().play("assets/light.wav", 0.8f);
            } else if (tried_ != near->id()) {
                tried_ = near->id();
                audio().play("assets/sputter.wav", 0.7f);
            }
        } else if (nearest > 2) {
            tried_ = 0;
        }

        session().set("glow", std::clamp(glow, 0.f, 1.f));
        if (glow <= 0) {
            session().set("phase", phase::Faded);
            audio().play("assets/fade.wav", 0.8f);
        }
        b->velocity = flight_ + wind + knock_ + pull;
    }

    void onTriggerEnter(vke::Entity& other) override {
        if (other.name.rfind("Bat", 0) != 0 || safe_ > 0 || session().get("phase", 0) != phase::Flying) return;
        safe_ = 1.3f;
        glm::vec3 away = transform().position - other.worldPosition();
        away.z = 0;
        away = glm::length(away) > 0.01f ? glm::normalize(away) : glm::vec3(0, -1, 0);
        knock_ = away * 9.f;
        flight_ = {};
        session().set("glow", std::max(0.f, session().get("glow", 1.f) - batBite / 100));
        audio().play("assets/bat.wav", 0.9f);
    }

    void onUpdate(float dt) override {
        time_ += dt;
        const float glow = session().get("glow", 1.f);
        const bool faded = session().get("phase", 0) == phase::Faded;
        shown_ = approach(shown_, glow, 8, dt);
        fall_ = faded ? std::min(1.f, fall_ + dt / 1.3f) : 0;

        if (auto* w = wings.get(scene())) {
            const float pace = glm::length(flight_);
            if (pace > 0.6f && !faded) heading_ = turnTowards(heading_, glm::degrees(std::atan2(-flight_.x, flight_.y)), 11, dt);
            else if (resting_) heading_ = turnTowards(heading_, 0, 3, dt);
            auto& t = w->transform();
            t.rotation.z = heading_ + (faded ? fall_ * 260 : std::sin(time_ * 5) * 4);
            t.position = {std::sin(time_ * 2.3f) * 0.05f, std::sin(time_ * 3.1f) * 0.08f - fall_ * 0.4f, 0};
            const float size = 1.7f * (1 - 0.45f * smooth(fall_));
            t.scale = {size, size, 1};
            if (auto* a = w->get<vke::SpriteAnimationComponent>()) a->play(resting_ && pace < 0.6f ? "rest" : "fly");
            if (auto* s = w->get<vke::SpriteComponent>()) {
                // Without glow the warm wings turn into a cold grey.
                const float warm = 0.1f + 0.9f * smooth(shown_ * 1.5f);
                const float blink = safe_ > 0 && std::fmod(safe_, 0.2f) > 0.1f ? 0.45f : 1.f;
                s->color = glm::vec4(glm::mix(glm::vec3(0.36f, 0.46f, 0.62f), glm::vec3(1), warm), blink * (1 - fall_ * 0.85f));
            }
        }
        if (auto* h = halo.get(scene())) {
            // The halo shows the glow. Too little for a lantern and it flickers.
            const float low = shown_ < LanternCost && !resting_ ? 1 : 0;
            const float flicker = 1 + 0.04f * std::sin(time_ * 7) - low * 0.22f * (0.5f + 0.5f * std::sin(time_ * 19) * std::sin(time_ * 7.7f));
            const float size = (2.4f + 7.6f * shown_) * flicker;
            h->transform().scale = {size, size, 1};
            if (auto* s = h->get<vke::SpriteComponent>()) s->color.a = (0.24f + 0.4f * shown_) * flicker * (1 - fall_);
        }
        if (auto* s = shadow.get(scene())) {
            if (auto* sprite = s->get<vke::SpriteComponent>()) sprite->color.a = 0.55f * (1 - fall_);
        }
        if (auto* dust = entity().get<vke::ParticleEmitterComponent>()) {
            dust->emitting = !faded && glm::length(flight_) > 1;
            dust->color.a = 0.15f + 0.6f * shown_;
        }
    }

private:
    glm::vec3 flight_{0}, knock_{0};
    float heading_ = 0, time_ = 0, shown_ = 1, fall_ = 0, safe_ = 0;
    bool resting_ = false, steering_ = false;
    uint32_t tried_ = 0;

    VKE_SCRIPT(Moth, VKE_PROPERTY(speed), VKE_PROPERTY(drain), VKE_PROPERTY(hover), VKE_PROPERTY(refill), VKE_PROPERTY(batBite),
               VKE_PROPERTY(restRadius), VKE_PROPERTY(touchRadius), VKE_PROPERTY(wings), VKE_PROPERTY(halo), VKE_PROPERTY(shadow))
};
