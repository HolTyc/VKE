#include "Crypt.hpp"
#include <vke/Application.hpp>
#include <vke/Keys.hpp>
using candle::state;

/// Everything on the glass while playing: prompts, messages, what is carried, danger, the fade, the pause menu.
class Overlay : public vke::Script {
public:
    std::string level;            // this scene, to start it again
    std::string title;            // shown at the beginning
    std::string hint;             // said a little later
    void onStart() override { session().set("level", level); menu(false); }

    void onUpdate(float dt) override {
        t_ += state.paused ? 0 : dt;
        if (!hinted_ && t_ > 4.5f) { hinted_ = true; if (!hint.empty() && state.messageUntil < state.clock) candle::say(hint, 7); }

        const bool prompt = state.promptUntil > state.clock && !state.paused && !state.caught;
        show("Prompt", prompt, "E / (A)   " + state.prompt);
        show("Message", state.messageUntil > state.clock && !state.paused, state.message);
        const std::string carried = state.item == "key" ? "Carrying: iron key" : state.item == "crank" ? "Carrying: brass crank" : state.item == "weight" ? "Carrying: counterweight. Too heavy to run." : "";
        show("Carried", !carried.empty() && !state.paused, carried);
        if (auto* u = ui("Title card")) {
            const float a = std::clamp(std::min(t_ - .3f, 4.2f - t_), 0.f, 1.f);
            u->text = title; u->color.a = a; u->visible = a > 0 && !state.paused;
        }
        if (auto* u = ui("Fade")) {
            const float in = std::clamp(1 - t_ / 1.2f, 0.f, 1.f), out = std::clamp(state.leaving, 0.f, 1.f);
            u->color = glm::vec4(out > 0 ? state.fadeColor : glm::vec3(0), std::max(in, out)); u->background = {0, 0, 0, 0};
            u->visible = u->color.a > .001f;
        }
        // danger: the edges of the picture close in, and the heart beats
        shown_ += (state.danger - shown_) * std::min(1.f, dt * 3);
        renderer().postProcessParams = {shown_, state.steady() ? 1.f : 0.f, state.caught ? 1.f : 0.f, 0};
        if (!state.paused) {
            beat_ -= dt * (shown_ > .1f ? .8f + shown_ : 0);
            if (beat_ <= 0) { beat_ = 1; if (shown_ > .1f) audio().play("assets/sounds/heart.wav", .3f + shown_ * .6f); }
            if (state.hunters > 0) --state.hunters; else state.danger = 0;
        }
        session().set("danger", state.danger);

        // pause
        if (input().pressed("pause") && !state.caught && state.leaving < 0) pause(!state.paused);
        if (!state.paused) return;
        if (clicked("Resume")) pause(false);
        else if (clicked("Restart")) { pause(false); loadScene(level); }
        else if (clicked("Mouse")) { sensitivity(); }
        else if (clicked("To title")) { pause(false); loadScene("scenes/main.scene"); }
    }

private:
    vke::UIComponent* ui(const char* name) { auto* e = scene().findByName(name); return e ? e->get<vke::UIComponent>() : nullptr; }
    bool clicked(const char* name) { auto* u = ui(name); return u && u->clicked; }
    void show(const char* name, bool on, const std::string& text) {
        if (auto* u = ui(name)) { u->visible = on; if (on) u->text = text; }
        if (auto* u = ui((std::string(name) + " back").c_str())) u->visible = on;
    }
    void sensitivity() {
        float s = session().get("sensitivity", 1.f) + .25f;
        if (s > 2.1f) s = .25f;
        session().set("sensitivity", s);
        label();
    }
    void label() { if (auto* u = ui("Mouse")) u->text = "Mouse speed: " + std::to_string(int(session().get("sensitivity", 1.f) * 100 + .5f)) + " %"; }
    void pause(bool on) { state.paused = on; setCursorCaptured(!on); menu(on); }
    void menu(bool on) {
        label();
        for (const char* n : {"Pause panel", "Pause text", "Resume", "Restart", "Mouse", "To title"}) if (auto* u = ui(n)) { u->visible = on; u->enabled = on; }
        session().set("paused", on);
    }
    float t_ = 0, shown_ = 0, beat_ = 0; bool hinted_ = false;
    VKE_SCRIPT(Overlay, VKE_PROPERTY(level), VKE_PROPERTY(title), VKE_PROPERTY(hint))
};

/// Title and ending: a camera that breathes, and buttons.
class Screen : public vke::Script {
public:
    bool ending = false;
    glm::vec3 ambient{.05f, .06f, .08f};
    void onStart() override {
        state = {};
        setCursorCaptured(false);
        from_ = transform().position; turn_ = transform().rotation;
        if (ending) {
            const int t = int(session().get("time", 0.f)), n = session().get("deaths", 0);
            const std::string s = std::to_string(t % 60);
            text("Result", "You found the way out in " + std::to_string(t / 60) + ":" + (s.size() < 2 ? "0" : "") + s + ". " +
                 (n == 0 ? "The dead never caught you." : n == 1 ? "The dead caught you once." : "The dead caught you " + std::to_string(n) + " times."));
        }
        session().set("finished", ending);
    }
    void onUpdate(float dt) override {
        t_ += dt;
        renderer().ambientLight = ambient;
        renderer().postProcessParams = {0, 0, 0, 0};
        transform().position = from_ + glm::vec3(std::sin(t_ * .23f) * .12f, std::sin(t_ * .31f) * .05f, 0);
        transform().rotation = turn_ + glm::vec3(std::sin(t_ * .29f) * .5f, std::sin(t_ * .19f) * 1.2f, 0);
        if (auto* e = scene().findByName("Fade")) if (auto* u = e->get<vke::UIComponent>()) {
            const glm::vec3 c = ending ? glm::vec3(1, .93f, .8f) : glm::vec3(0);
            const float a = leaving_ >= 0 ? leaving_ : 1 - t_ / (ending ? 2.5f : 1.2f);
            u->color = glm::vec4(leaving_ >= 0 ? glm::vec3(0) : c, std::clamp(a, 0.f, 1.f)); u->visible = a > 0;
        }
        if (leaving_ >= 0) { leaving_ += dt * 1.3f; if (leaving_ > 1) loadScene(next_); return; }
        if (clicked("Start")) {
            const float s = session().get("sensitivity", 1.f);
            session().clear(); session().set("sensitivity", s);
            leaving_ = 0; next_ = "scenes/level1.scene";
        }
        if (clicked("Again")) { leaving_ = 0; next_ = "scenes/main.scene"; }
        if (clicked("Quit")) app().close();
    }
private:
    bool clicked(const char* name) { auto* e = scene().findByName(name); auto* u = e ? e->get<vke::UIComponent>() : nullptr; return u && u->clicked; }
    void text(const char* name, const std::string& s) { if (auto* e = scene().findByName(name)) if (auto* u = e->get<vke::UIComponent>()) u->text = s; }
    glm::vec3 from_{0}, turn_{0}; float t_ = 0, leaving_ = -1; std::string next_;
    VKE_SCRIPT(Screen, VKE_PROPERTY(ending), VKE_PROPERTY(ambient))
};

/// Follows places in a circle without a body: the skeleton behind the title, birds of the ending.
class Stroll : public vke::Script {
public:
    glm::vec3 to{4, 0, 0}; float seconds = 8;
    void onStart() override { from_ = transform().position; }
    void onUpdate(float dt) override { t_ += dt; transform().position = from_ + to * std::fmod(t_ / seconds, 1.f); }
private:
    glm::vec3 from_{0}; float t_ = 0;
    VKE_SCRIPT(Stroll, VKE_PROPERTY(to), VKE_PROPERTY(seconds))
};
