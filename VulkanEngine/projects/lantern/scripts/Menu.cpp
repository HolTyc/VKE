#include "Shared.hpp"

// The title and the end screen: a moth that circles a lantern, buttons, the curtain and the total time.
class Menu : public vke::Script {
public:
    std::string first = "scenes/garden1.scene";
    std::string title = "";             // empty on the title itself
    vke::EntityRef moth;
    glm::vec3 center{0, 0, 0};
    glm::vec3 orbit{3, 1.6f, 0};

    void onStart() override {
        const int total = static_cast<int>(session().get("time", 0.f));
        const std::string text = std::to_string(total / 60 % 100) + ":" + (total % 60 < 10 ? "0" : "") + std::to_string(total % 60);
        // The digits are sprites with one clip per digit: "Time 1" to "Time 5", right aligned.
        for (int i = 0; i < 5; ++i) {
            auto* e = scene().findByName("Time " + std::to_string(i + 1));
            auto* clip = e ? e->get<vke::SpriteAnimationComponent>() : nullptr;
            if (!clip) continue;
            const int at = i - (5 - static_cast<int>(text.size()));
            if (at < 0) e->get<vke::SpriteComponent>()->color.a = 0;
            else clip->play(text[at] == ':' ? "colon" : std::string(1, text[at]));
        }
    }

    void onUpdate(float dt) override {
        time_ += dt;
        if (clicked("Start")) { session().clear(); goal_ = first; }
        if (clicked("Title")) goal_ = title;
        if (!goal_.empty() && !chosen_) { chosen_ = true; audio().play("assets/leave.wav", 0.6f); }
        curtain_ = goal_.empty() ? std::max(0.f, curtain_ - dt / 0.9f) : std::min(1.f, curtain_ + dt / 0.6f);
        if (chosen_ && curtain_ >= 1 && !gone_) gone_ = loadScene(goal_);
        if (auto* e = scene().findByName("Curtain"))
            if (auto* u = e->get<vke::UIComponent>()) { u->color.a = smooth(curtain_); u->visible = curtain_ > 0; }

        if (auto* m = moth.get(scene())) {
            auto place = [&](float t) {
                const float r = 1 + 0.18f * std::sin(t * 1.7f) + 0.12f * std::sin(t * 2.9f + 1);
                return center + glm::vec3(std::cos(t) * orbit.x * r, std::sin(t) * orbit.y * r + 0.25f * std::sin(t * 3.1f), 0);
            };
            const float t = time_ * 0.8f;
            const glm::vec3 now = place(t), ahead = place(t + 0.05f) - now;
            m->transform().position = now;
            m->transform().rotation.z = glm::degrees(std::atan2(-ahead.x, ahead.y));
        }
    }

private:
    bool clicked(const char* name) {
        auto* e = scene().findByName(name);
        auto* u = e ? e->get<vke::UIComponent>() : nullptr;
        return u && u->clicked && goal_.empty();
    }
    std::string goal_;
    float time_ = 0, curtain_ = 1;
    bool chosen_ = false, gone_ = false;

    VKE_SCRIPT(Menu, VKE_PROPERTY(first), VKE_PROPERTY(title), VKE_PROPERTY(moth), VKE_PROPERTY(center), VKE_PROPERTY(orbit))
};
