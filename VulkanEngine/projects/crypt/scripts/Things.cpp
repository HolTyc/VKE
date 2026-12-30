#include "Crypt.hpp"
using candle::state;

/// The fire of a torch.
class Flicker : public vke::Script {
public:
    void onStart() override {
        phase_ = std::fmod(std::abs(entity().worldPosition().x * 3.7f + entity().worldPosition().z * 1.3f), 10.f);
        for (auto* c : entity().children()) {
            if (auto* l = c->get<vke::LightComponent>()) { light_ = c->id(); base_ = l->intensity; }
            else if (c->has<vke::MeshRendererComponent>()) { flame_ = c->id(); size_ = c->transform().scale; }
        }
    }
    void onUpdate(float dt) override {
        phase_ += dt;
        const float w = std::sin(phase_ * 9) * .5f + std::sin(phase_ * 14.7f + 2) * .3f + std::sin(phase_ * 23.1f) * .2f;
        if (auto* e = scene().find(light_)) e->get<vke::LightComponent>()->intensity = base_ * (1 + .1f * w);
        if (auto* e = scene().find(flame_)) {
            e->transform().scale = size_ * glm::vec3(1 - .08f * w, 1 + .16f * w, 1 - .08f * w);
            e->transform().rotation = {w * 6, phase_ * 40, std::sin(phase_ * 6) * 6};
        }
    }
private:
    float phase_ = 0, base_ = 1; uint32_t light_ = 0, flame_ = 0; glm::vec3 size_{1};
    VKE_SCRIPT(Flicker)
};

/// Something to take along: key, crank, counterweight.
class Pickup : public vke::Script {
public:
    std::string item = "key";     // name in session()
    std::string prompt = "Take the key";
    std::string text;             // said when taken
    bool spins = true;
    void onStart() override { session().set(item, false); y_ = transform().position.y; }
    void onFixedUpdate(float) override {
        if (!candle::offered(entity().worldPosition(), prompt) || !input().pressed("use")) return;
        session().set(item, true);
        state.item = item;
        state.heavy = item == "weight";
        audio().play("assets/sounds/pickup.wav", .7f);
        candle::say(text, 6);
        scene().destroyEntity(entity().id());
    }
    void onUpdate(float dt) override {
        if (!spins || state.paused) return;
        t_ += dt;
        transform().rotation.y += 50 * dt;
        transform().position.y = y_ + .05f * std::sin(t_ * 2);
    }
private:
    float y_ = 0, t_ = 0;
    VKE_SCRIPT(Pickup, VKE_PROPERTY(item), VKE_PROPERTY(prompt), VKE_PROPERTY(text), VKE_PROPERTY(spins))
};

/// A gate that rises. With an item in `needs` it is locked.
class Gate : public vke::Script {
public:
    std::string needs;
    std::string prompt = "Open", locked = "Locked.";
    void onStart() override { y_ = transform().position.y; session().set("gate open", false); }
    void onFixedUpdate(float) override {
        if (open_ || !candle::offered(entity().worldPosition() + glm::vec3(0, 1.2f, 0), prompt) || !input().pressed("use")) return;
        if (!needs.empty() && !session().get(needs, false)) { candle::say(locked); audio().play("assets/sounds/unlock.wav", .3f, .7f); return; }
        open_ = true;
        state.item.clear();
        session().set("gate open", true);
        entity().remove<vke::ColliderComponent>();
        audio().play("assets/sounds/unlock.wav", .8f);
        audio().play("assets/sounds/gate.wav", .8f);
    }
    void onUpdate(float dt) override {
        if (open_ && !state.paused && up_ < 2.95f) { up_ = std::min(2.95f, up_ + dt * 1.4f); transform().position.y = y_ + up_; }
    }
private:
    bool open_ = false; float y_ = 0, up_ = 0;
    VKE_SCRIPT(Gate, VKE_PROPERTY(needs), VKE_PROPERTY(prompt), VKE_PROPERTY(locked))
};

/// The place where an item is put to work: the winch, or the hook of the counterweight.
class Machine : public vke::Script {
public:
    std::string needs = "crank", starts = "barge on";
    std::string prompt = "Use", locked = "Something is missing.", text;
    vke::EntityRef part;          // appears when the item is in place
    float turn = 0;               // degrees per second the part turns
    void onStart() override {
        session().set(starts, false);
        if (auto* p = part.get(scene())) { size_ = p->transform().scale; p->transform().scale = glm::vec3(.0001f); }
    }
    void onFixedUpdate(float) override {
        if (on_ || !candle::offered(entity().worldPosition() + glm::vec3(0, 1.1f, 0), prompt) || !input().pressed("use")) return;
        if (!session().get(needs, false)) { candle::say(locked, 5); audio().play("assets/sounds/unlock.wav", .3f, .7f); return; }
        on_ = true;
        session().set(needs, false); session().set(starts, true);
        state.item.clear(); state.heavy = false;
        if (auto* p = part.get(scene())) p->transform().scale = size_;
        audio().play("assets/sounds/winch.wav", .9f);
        candle::say(text, 6);
    }
    void onUpdate(float dt) override {
        if (!on_ || state.paused) return;
        t_ += dt;
        if (auto* p = part.get(scene()); p && t_ < 3) p->transform().rotation.z += turn * dt;
    }
private:
    bool on_ = false; float t_ = 0; glm::vec3 size_{1};
    VKE_SCRIPT(Machine, VKE_PROPERTY(needs), VKE_PROPERTY(starts), VKE_PROPERTY(prompt), VKE_PROPERTY(locked), VKE_PROPERTY(text), VKE_PROPERTY(part), VKE_PROPERTY(turn))
};

/// Barge and lift: goes between its first place and `travel` away from it.
class Ferry : public vke::Script {
public:
    std::string needs = "barge on";
    glm::vec3 travel{0, 0, -9};
    float speed = 1.6f, wait = 4;
    bool calls = false;           // a lift: leaves when the player stands on it, comes to the floor the player is on
    void onStart() override { from_ = transform().position; }
    void onFixedUpdate(float dt) override {
        auto* b = body();
        if (!b) return;
        const float length = glm::length(travel);
        const glm::vec3 dir = travel / length;
        const float at = glm::dot(transform().position - from_, dir);
        float v = 0;
        if (session().get(needs, false) && !state.paused) {
            const bool aboard = state.ground == entity().uuid();
            if (std::abs(goal_ - at) < .01f) {
                rest_ += dt;
                if (!calls) { if (rest_ > wait) go(goal_ > 0 ? 0 : length); }
                else if (aboard && !was_ && rest_ > .3f) boarded_ = true;
                else if (!aboard && rest_ > 1.5f) {      // called from the other end
                    const float mine = glm::dot(state.feet - from_, dir);
                    if (goal_ > 0 ? mine < length * .5f : mine > length * .8f) go(goal_ > 0 ? 0 : length);
                }
                if (calls && boarded_ && rest_ > .3f) { hold_ += dt; if (!aboard) boarded_ = false, hold_ = 0; else if (hold_ > wait) go(goal_ > 0 ? 0 : length); }
            } else {
                const float left = goal_ - at, brake = std::sqrt(2 * 1.2f * std::abs(left));
                v_ = std::min({v_ + 1.2f * dt, speed, brake});
                v = std::copysign(std::min(v_, std::abs(left) / dt), left);
            }
            was_ = aboard;
        }
        b->velocity = dir * v;
        if (auto* a = entity().get<vke::AudioSourceComponent>()) {
            const bool moves = std::abs(v) > .05f;
            if (moves && !loud_) a->play();
            if (!moves && loud_) a->stop();
            loud_ = moves;
        }
        session().set("ferry", at / length);
        session().set("ferry moves", std::abs(v) > .05f);
    }
private:
    void go(float where) { goal_ = where; rest_ = 0; hold_ = 0; v_ = .05f; boarded_ = false; }
    glm::vec3 from_{0};
    float goal_ = 0, rest_ = 0, v_ = 0, hold_ = 0;
    bool was_ = false, boarded_ = false, loud_ = false;
    VKE_SCRIPT(Ferry, VKE_PROPERTY(needs), VKE_PROPERTY(travel), VKE_PROPERTY(speed), VKE_PROPERTY(wait), VKE_PROPERTY(calls))
};

/// The end of a level.
class WayOut : public vke::Script {
public:
    std::string to = "scenes/level2.scene";
    void onTriggerEnter(vke::Entity& other) override { if (other.name == "Player" && !state.caught) candle::leaveTo(to); }
    VKE_SCRIPT(WayOut, VKE_PROPERTY(to))
};

/// Says something once when the player comes by.
class Whisper : public vke::Script {
public:
    std::string text; float seconds = 6;
    void onTriggerEnter(vke::Entity& other) override {
        if (other.name != "Player" || said_) return;
        said_ = true; candle::say(text, seconds);
    }
private:
    bool said_ = false;
    VKE_SCRIPT(Whisper, VKE_PROPERTY(text), VKE_PROPERTY(seconds))
};

/// The last thing to do: ring the bell.
class BellRope : public vke::Script {
public:
    vke::EntityRef bell;
    void onFixedUpdate(float) override {
        if (rung_ || !candle::offered(entity().worldPosition() + glm::vec3(0, 1.3f, 0), "Ring the bell", 2.6f) || !input().pressed("use")) return;
        rung_ = true;
        session().set("rung", true);
        audio().play("assets/sounds/bell.wav", 1);
        candle::say("The bell wakes the morning.", 6);
    }
    void onUpdate(float dt) override {
        if (!rung_ || state.paused) return;
        const float before = t_;
        t_ += dt;
        transform().position.y += std::cos(t_ * 3) * .5f * dt;
        if (auto* b = bell.get(scene())) b->transform().rotation.z = std::sin(t_ * 3) * 24 * std::min(1.f, t_);
        if (before < 2.1f && t_ >= 2.1f) audio().play("assets/sounds/bell.wav", 1);
        if (t_ > 4.2f) candle::leaveTo("scenes/end.scene", {1, .93f, .8f});
    }
private:
    bool rung_ = false; float t_ = 0;
    VKE_SCRIPT(BellRope, VKE_PROPERTY(bell))
};

/// Lets the ripples of the water move: hands the seconds to shaders/water.frag.
class Ripples : public vke::Script {
public:
    void onUpdate(float dt) override {
        if (state.paused) return;
        t_ += dt;
        if (auto* m = entity().get<vke::MeshRendererComponent>()) m->material.uvScale = 1 + t_;
    }
private:
    float t_ = 0;
    VKE_SCRIPT(Ripples)
};
