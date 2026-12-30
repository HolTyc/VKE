#include "Shared.hpp"

// Runs one garden: its name, the curtain, the bar, the time, and which scene comes next.
class Garden : public vke::Script {
public:
    std::string self = "";
    std::string next = "scenes/end.scene";

    void onStart() override {
        // The name is only shown on the first visit, not again after every failed attempt.
        named_ = session().get("seen", std::string()) == self;
        session().set("seen", self);
    }

    void onFixedUpdate(float dt) override {
        const int now = session().get("phase", 0);
        if (now == phase::Flying) {
            session().set("time", session().get("time", 0.f) + dt);
            if (input().pressed("restart")) leave(self);
            if (input().pressed("menu")) leave("scenes/main.scene");
        }
        if (now != phase::Flying) after_ += dt;
        if (now == phase::Faded && after_ > 1.1f) leave(self);
        if (now == phase::Leaving && after_ > 0.35f) leave(next);
        if (goal_.empty()) {
            curtain_ = std::max(0.f, curtain_ - dt / 0.7f);
        } else {
            curtain_ = std::min(1.f, curtain_ + dt / 0.6f);
            if (curtain_ >= 1 && !gone_) gone_ = loadScene(goal_);
        }
    }

    void onUpdate(float dt) override {
        time_ += dt;
        const float glow = session().get("glow", 1.f);
        bar_ = approach(bar_, glow, 12, dt);
        if (auto* u = widget("Glow bar")) {
            u->value = bar_;
            const float low = bar_ < LanternCost ? 0.5f + 0.5f * std::sin(time_ * 9) : 0;
            u->color = glm::mix(glm::vec4(1, 0.74f, 0.33f, 1), glm::vec4(0.95f, 0.36f, 0.28f, 1), bar_ < LanternCost ? 0.45f + 0.45f * low : 0.f);
        }
        if (auto* u = widget("Curtain")) {
            u->color.a = smooth(curtain_);
            u->visible = curtain_ > 0;
        }
        if (auto* u = widget("Garden name")) {
            const float in = smooth((time_ - 0.3f) / 0.8f), out = smooth((time_ - 2.6f) / 1.1f);
            u->color.a = named_ ? 0 : in * (1 - out);
            u->visible = u->color.a > 0;
        }
    }

private:
    void leave(const std::string& scene) { if (goal_.empty()) goal_ = scene; }
    vke::UIComponent* widget(const char* name) {
        auto* e = scene().findByName(name);
        return e ? e->get<vke::UIComponent>() : nullptr;
    }
    std::string goal_;
    float curtain_ = 1, after_ = 0, time_ = 0, bar_ = 1;
    bool named_ = false, gone_ = false;

    VKE_SCRIPT(Garden, VKE_PROPERTY(self), VKE_PROPERTY(next))
};
