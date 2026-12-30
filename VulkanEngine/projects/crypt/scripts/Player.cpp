#include "Crypt.hpp"
#include <vke/Keys.hpp>
using candle::state;

/// Walks, looks around and holds the candle. Children: "Eyes" with the camera, below it "Hand" with the candle.
class Player : public vke::Script {
public:
    float speed = 2.8f, runSpeed = 4.4f, wadeSpeed = 1.5f;
    float turnSpeed = 150;        // degrees per second with a gamepad
    float yaw = 0;                // where to look at the start

    void onStart() override {
        const int deaths = session().get("deaths", 0);
        state = {};
        session().set("deaths", deaths);
        session().set("caught", false);
        setCursorCaptured(true);
        mouse_ = mousePosition();
        yaw_ = yaw;
        publish();
    }

    void onFixedUpdate(float dt) override {
        auto* b = body();
        if (!b) return;
        glm::vec2 way(input().axis("move_x"), input().axis("move_y"));
        if (glm::length(way) > 1) way = glm::normalize(way);
        const bool frozen = state.paused || state.caught || state.leaving >= 0;
        if (frozen) way = {0, 0};
        const bool running = input().held("run") && !state.heavy && !state.wet;
        const float y = glm::radians(yaw_);
        const glm::vec3 forward(-std::sin(y), 0, -std::cos(y)), right(-forward.z, 0, forward.x);
        const float top = state.wet ? wadeSpeed : running ? runSpeed : state.heavy ? speed * .8f : speed;
        const glm::vec3 want = (forward * way.y + right * way.x) * top;
        if (b->grounded) {
            const glm::vec3 now(b->velocity.x, 0, b->velocity.z);
            const glm::vec3 d = want - now;
            const float l = glm::length(d), most = 26 * dt;
            b->velocity = now + (l > most ? d / l * most : d);
        }
        const float pace = b->grounded ? glm::length(glm::vec2(b->velocity.x, b->velocity.z)) : 0;

        state.feet = transform().position - glm::vec3(0, .85f, 0);
        state.ground = b->grounded ? b->ground : 0;
        const auto* ground = b->grounded ? scene().findByUuid(b->ground) : nullptr;
        const auto* carrier = ground ? const_cast<vke::Entity*>(ground)->get<vke::RigidBodyComponent>() : nullptr;
        state.riding = carrier && carrier->kinematic;
        const bool wasWet = state.wet;
        state.wet = wet_ > 0 && state.feet.y < waterLine_ - .25f;
        if (state.wet && !wasWet) {
            audio().play("assets/sounds/splash.wav", .8f);
            if (state.lit) { state.lit = false; audio().play("assets/sounds/blowout.wav", .6f); candle::say("The water takes your light."); }
        }
        if (!state.paused) state.still = pace > .25f ? 0 : state.still + dt;
        state.heard = pace < .3f ? 0 : state.wet ? 6 : running ? 7.5f : 2.6f;

        if (!frozen && input().pressed("candle")) {
            if (state.lit) { state.lit = false; audio().play("assets/sounds/blowout.wav", .6f); }
            else if (state.wet) candle::say("Too wet. Get out of the water first.");
            else { state.lit = true; state.still = 0; audio().play("assets/sounds/light.wav", .6f); }
        }
        const bool steady = state.steady();
        if (steady && !steady_) audio().play("assets/sounds/steady.wav", .35f);
        steady_ = steady;

        // steps
        walked_ += pace * dt;
        if (walked_ > (running ? 1.9f : 1.45f)) {
            walked_ = 0;
            if (state.wet) audio().play("assets/sounds/splash.wav", .35f, .9f + vke::random() * .3f);
            else audio().play("assets/sounds/step" + std::to_string(1 + int(vke::random() * 2.99f)) + ".wav", running ? .55f : .3f, .9f + vke::random() * .2f);
        }
        pace_ = pace;
        publish();
    }

    void onTriggerEnter(vke::Entity& other) override { if (other.name == "Water") { ++wet_; waterLine_ = other.worldPosition().y; } }
    void onTriggerExit(vke::Entity& other) override { if (other.name == "Water") --wet_; }

    void onUpdate(float dt) override {
        if (!state.paused) state.clock += dt;
        auto* eyes = scene().findByName("Eyes");
        auto* hand = scene().findByName("Hand");
        if (!eyes || !hand) return;

        const glm::vec2 now = mousePosition();
        const glm::vec2 moved = now - mouse_;
        mouse_ = now;
        const bool frozen = state.paused || state.caught || state.leaving >= 0;
        if (!frozen && ++frames_ > 2 && cursorCaptured()) {     // the first positions after capturing the mouse jump
            const float s = .09f * session().get("sensitivity", 1.f);
            yaw_ -= moved.x * s;
            pitch_ -= moved.y * s;
        }
        if (!frozen) {
            const auto curve = [](float v) { return v * std::abs(v); };
            yaw_ -= curve(input().axis("look_x")) * turnSpeed * dt;
            pitch_ += curve(input().axis("look_y")) * turnSpeed * .7f * dt;
        }
        if (state.caught) {                                     // look at what has caught you
            const glm::vec3 way = state.grabbedBy + glm::vec3(0, .6f, 0) - state.eye;
            const float want = glm::degrees(std::atan2(-way.x, -way.z));
            yaw_ += std::remainder(want - yaw_, 360.f) * std::min(1.f, dt * 9);
            pitch_ += (glm::degrees(std::atan2(way.y, glm::length(glm::vec2(way.x, way.z)))) - pitch_) * std::min(1.f, dt * 9);
            caughtFor_ += dt;
            if (caughtFor_ > 1.1f && state.leaving < 0) {
                session().set("deaths", session().get("deaths", 0) + 1);
                candle::leaveTo(session().get("level", std::string("scenes/level1.scene")));
            }
        }
        pitch_ = std::clamp(pitch_, -80.f, 80.f);
        transform().rotation = {0, yaw_, 0};

        bob_ += pace_ * dt * 2.1f;
        const float swing = std::min(1.f, pace_ / 3);
        auto& e = eyes->transform();
        e.position = {std::cos(bob_) * .018f * swing, .72f + std::abs(std::sin(bob_)) * .045f * swing, 0};
        e.rotation = {pitch_ + (state.caught ? (vke::random() - .5f) * 3 : 0), 0, state.caught ? (vke::random() - .5f) * 4 : 0};
        state.eye = eyes->worldPosition();
        state.look = glm::normalize(glm::vec3(eyes->worldMatrix() * glm::vec4(0, 0, -1, 0)));

        // the hand follows a little late
        sway_ += (glm::clamp(moved * .0012f, glm::vec2(-.04f), glm::vec2(.04f)) - sway_) * std::min(1.f, dt * 8);
        // near a wall the arm bends, so that the candle does not end up inside of it
        const auto wall = vke::Physics::raycast(scene(), state.eye, state.look + glm::vec3(state.look.z, 0, -state.look.x) * -.45f, 1.1f, &entity());
        const float want = wall ? std::clamp((1.0f - wall.distance) * .8f, 0.f, .34f) : 0;
        bent_ += (want - bent_) * std::min(1.f, dt * 10);
        down_ = candle::approach(down_, state.lit ? 0.f : 1.f, dt * 3.5f);
        hand->transform().position = {.34f - sway_.x + std::cos(bob_) * .012f * swing,
                                      -.10f + sway_.y - std::abs(std::sin(bob_)) * .018f * swing - down_ * .32f, -.56f + down_ * .1f + bent_};
        burn(dt);

        session().set("time", session().get("time", 0.f) + (state.paused || state.leaving >= 0 ? 0 : dt));
        if (state.leaving >= 0 && !state.paused) {
            state.leaving += dt;
            if (state.leaving > 1) loadScene(state.next);
        }
    }

private:
    void burn(float dt) {
        const float calm = state.steady() ? 1.f : 0.f;
        calm_ = candle::approach(calm_, calm, dt * (calm > calm_ ? 2.2f : 6.f));
        burn_ = candle::approach(burn_, state.lit ? 1.f : 0.f, dt * 5);
        flicker_ += dt;
        const float wild = std::sin(flicker_ * 11) * .5f + std::sin(flicker_ * 17.3f + 1) * .3f + std::sin(flicker_ * 29.1f) * .2f;
        const float f = 1 + wild * (.13f * (1 - calm_) + .015f);
        if (auto* flame = scene().findByName("Candle flame")) {
            const float tall = burn_ * (.17f + .07f * calm_ - .03f * std::min(1.f, pace_ / 4)) * f;
            flame->transform().scale = {burn_ * (.17f - .02f * calm_) + .0001f, tall + .0001f, burn_ * .17f + .0001f};
            flame->transform().rotation.x = std::min(1.f, pace_ / 4) * 28 + wild * 5 * (1 - calm_);
            flame->transform().rotation.z = wild * 6 * (1 - calm_);
            if (auto* m = flame->get<vke::MeshRendererComponent>()) m->material.albedo = glm::mix(glm::vec4(1, .34f, .05f, 1), glm::vec4(1, .60f, .20f, 1), calm_);
        }
        const glm::vec3 color = glm::mix(glm::vec3(1, .62f, .30f), glm::vec3(1, .80f, .52f), calm_);
        if (auto* l = lightOf("Candle light")) { l->intensity = burn_ * (1.55f + .75f * calm_) * f; l->color = color; }
        if (auto* l = lightOf("Candle glow")) { l->intensity = burn_ * (.55f + .5f * calm_) * f + .0001f; l->color = color; }
        // eyes get used to the dark
        dark_ = candle::approach(dark_, state.lit ? 0.f : 1.f, dt * .5f);
        renderer().ambientLight = glm::mix(glm::vec3(.050f, .062f, .078f), glm::vec3(.115f, .150f, .175f), dark_);
    }

    vke::LightComponent* lightOf(const char* name) { auto* e = scene().findByName(name); return e ? e->get<vke::LightComponent>() : nullptr; }

    void publish() {
        session().set("steady", state.steady());
        session().set("lit", state.lit);
        session().set("wet", state.wet);
        session().set("riding", state.riding);
        session().set("item", state.item);
        session().set("yaw", yaw_);
    }

    glm::vec2 mouse_{0}, sway_{0};
    float yaw_ = 0, pitch_ = 0, bob_ = 0, pace_ = 0, walked_ = 0, caughtFor_ = 0;
    float calm_ = 0, burn_ = 1, flicker_ = 0, down_ = 0, dark_ = 0, bent_ = 0, waterLine_ = 0;
    int frames_ = 0, wet_ = 0;
    bool steady_ = false;
    VKE_SCRIPT(Player, VKE_PROPERTY(speed), VKE_PROPERTY(runSpeed), VKE_PROPERTY(wadeSpeed), VKE_PROPERTY(turnSpeed), VKE_PROPERTY(yaw))
};
