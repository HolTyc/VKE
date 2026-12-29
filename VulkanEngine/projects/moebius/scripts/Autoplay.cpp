#include "Game.hpp"

#include <vke/Application.hpp>

#include <cstdio>
#include <cstdlib>
#include <functional>

using namespace game;

// Plays the whole game by itself and says whether it can be finished. Does
// nothing unless MOEBIUS_AUTOPLAY names a folder, where it leaves pictures.
//
//     MOEBIUS_AUTOPLAY=/tmp/shots VKE_HEADLESS=1 "build/Moebius/Moebius"
class Autoplay : public vke::Script {
public:
    void onStart() override {
        const char* where = std::getenv("MOEBIUS_AUTOPLAY");
        if (!where) return;
        folder = where;
        trace = std::getenv("MOEBIUS_TRACE") != nullptr;
        input().source = [this](const std::string& key) { return keys.find("<" + key + ">") != std::string::npos ? 1.f : 0.f; };
        plan();
    }
    void onDestroy() override {
        if (!folder.empty()) input().source = nullptr;
    }

    void onUpdate(float dt) override {
        if (folder.empty() || step >= steps.size()) return;
        elapsed += dt;
        total += dt;
        if (trace && int(total * 10) != int((total - dt) * 10))
            std::fprintf(stderr, "%6.1f %-18s %6.2f %6.2f %6.2f  ground %d  %s\n", total, steps[step].name.c_str(), eye().x, eye().y, eye().z, state.grounded, keys.c_str());
        const Step& now = steps[step];
        const bool done = now.run(elapsed);
        if (!done && elapsed < now.limit) return;
        if (!done && now.required) {
            ++failed;
            const glm::vec3 p = eye();
            std::fprintf(stderr, "FAILED: %s (at %.2f %.2f %.2f, step %zu)\n", now.name.c_str(), p.x, p.y, p.z, step);
            app().renderer().screenshot(folder + "/99-failed.ppm");
            steps.resize(step + 1);
            pause(0.2f);
        }
        keys.clear();
        elapsed = 0;
        if (++step < steps.size()) return;
        std::fprintf(stderr, "%s after %.1f s\n", failed ? "NOT FINISHED" : "FINISHED", total);
        app().close();
    }
    VKE_SCRIPT(Autoplay)

private:
    struct Step {
        std::string name;
        float limit;
        bool required;
        std::function<bool(float)> run; // seconds since the step began -> done
    };

    vke::Entity& find(const char* name) const { return *scene().findByName(name); }
    glm::vec3 eye() const { return find("Player").worldPosition(); }
    static glm::vec3 flat(glm::vec3 v) { return {v.x, 0, v.z}; }
    void lookAt(glm::vec3 p) {
        const glm::vec3 d = glm::normalize(p - eye());
        state.look = glm::degrees(glm::vec3(std::asin(d.y), std::atan2(-d.x, -d.z), 0));
    }

    void act(const char* name, float limit, std::function<bool(float)> run, bool required = true) { steps.push_back({name, limit, required, std::move(run)}); }
    void pause(float seconds) { act("wait", seconds, [](float) { return false; }, false); }
    void picture(const char* name) {
        pause(0.05f);
        act("picture", 0.1f, [this, name = std::string(name), taken = false](float) mutable {
            if (!std::exchange(taken, true)) app().renderer().screenshot(folder + "/" + name + ".ppm");
            return false;
        }, false);
    }
    void press(const char* key) {
        act("press", 0.08f, [this, key = "<" + std::string(key) + ">"](float) { keys = key; return false; }, false);
        pause(0.08f);
    }
    void walk(glm::vec3 to, float limit = 6, const char* extra = "") {
        act("walk", limit, [this, to, extra = std::string(extra)](float) {
            const glm::vec3 d = flat(to - eye());
            if (glm::length(d) < 0.18f) return true;
            lookAt(eye() + d);
            keys = "<W>" + extra;
            return false;
        });
    }
    // Runs at something and jumps when the edge is near.
    void leap(glm::vec3 to, float edge, float height) {
        act("leap", 4, [this, to, edge, height](float t) {
            const glm::vec3 d = flat(to - eye());
            if (glm::length(d) > 0.1f) lookAt(eye() + d + glm::vec3(0, -0.25f * glm::length(d), 0));
            keys = glm::length(d) > 0.25f ? "<W>" : "";
            if (eye().z < edge + 0.35f && eye().z > edge - 0.4f && state.grounded) keys += "<Space>";
            return t > 0.3f && state.grounded && std::abs(eye().y - eyeHeight - height) < 0.05f && glm::length(d) < 0.5f;
        });
        pause(0.1f);
    }
    void look(glm::vec3 at) { act("look", 0.05f, [this, at](float) { lookAt(at); return false; }, false); }
    void shoot(const char* button, const char* portal, glm::vec3 at) {
        look(at);
        press(button);
        act("open a portal", 2, [this, portal = std::string(portal), at](float) {
            auto& e = find(portal.c_str());
            return e.get<vke::PortalComponent>()->open >= 1 && glm::length(e.worldPosition() - at) < 2;
        });
    }

    void plan() {
        pause(0.6f);
        act("stand", 2, [this](float) { return state.grounded && std::abs(eye().y - eyeHeight) < 0.02f; });
        look({0, 0.6f, -10});
        picture("01-first-person");
        press("V");
        pause(1.4f);
        picture("02-outside");
        look({3, 0.2f, 0});
        pause(0.5f);
        picture("03-idle");
        act("run", 0.55f, [this](float) { lookAt(eye() + glm::vec3(-1, -0.2f, 0.4f)); keys = "<W>"; return false; }, false);
        picture("04-run");
        act("into the slime", 5, [this](float) { lookAt(eye() + glm::vec3(3 - eye().x, -0.3f, -1)); keys = "<W>"; return eye().y < 0; });
        act("back from the slime", 3, [this](float) { return state.grounded && eye().z > 2.5f; });
        walk({0, 0, -4});
        leap({0, 0, -7.9f}, -6, 0.4f);
        act("jump", 0.32f, [this](float t) { keys = t < 0.1f ? "<Space>" : ""; return false; }, false);
        picture("05-jump");
        act("land", 2, [this](float) { return state.grounded; });
        leap({1.7f, 0, -10.7f}, -8.7f, 0.95f);
        leap({-0.4f, 0, -13.4f}, -11.5f, 1.5f);
        leap({0, 0, -16.9f}, -14.2f, 1.6f);
        walk({0, 0, -19.0f});
        act("platform arrives", 12, [this](float) {
            const auto& p = find("Platform");
            return p.worldPosition().z > -20.85f && glm::length(p.get<vke::RigidBodyComponent>()->velocity) < 0.05f;
        });
        walk({0, 0, -20.8f});
        look({0, 1.8f, -30});
        pause(2.2f);
        picture("06-platform");
        act("ride across", 6, [this](float) { return state.grounded && eye().z < -27 && glm::length(find("Platform").get<vke::RigidBodyComponent>()->velocity) < 0.05f; });
        walk({0, 0, -30});
        walk({0, 0, -35.2f});
        look({0, 2.4f, -37.6f});
        press("V");
        pause(0.8f);
        picture("07-looper");
        walk({0, 0, -37.4f});
        act("take the gun", 1, [this](float) { return state.hasGun; });
        look({-6, 2.6f, -37.5f});
        pause(0.3f);
        picture("08-gun");
        act("fire", 0.1f, [this](float) { keys = "<MouseLeft>"; return false; }, false);
        picture("09-recoil");
        shoot("MouseRight", "Pink Portal", {3.6f, 2.5f, -54});
        shoot("MouseLeft", "Mint Portal", {3.6f, 2.5f, -34});
        walk({3.4f, 0, -38.9f});
        look({3.6f, 1.96f, -37.4f});
        press("E");
        act("carry", 1, [this](float) { return state.carrying; });
        press("V");
        look({3.4f, 2.3f, -34});
        pause(0.9f);
        picture("10-carry");
        act("into the portal", 3, [this](float) { lookAt(eye() + glm::vec3(3.6f - eye().x, -0.02f, 1)); keys = "<W><LeftShift>"; return eye().z < -52; });
        picture("11-camera-behind");
        act("come out", 1.0f, [this](float) { keys = "<W><LeftShift>"; return eye().z > -52.4f; });
        act("still holding it", 1, [this](float) { return state.carrying && glm::length(find("Power Cell").worldPosition() - eye()) < 2; });
        look({3.5f, 2.3f, -50.5f});
        pause(0.4f);
        act("onto the pad", 2, [this](float) {
            const glm::vec3 d = flat(glm::vec3(3.5f, 0, -50.5f) - find("Power Cell").worldPosition());
            lookAt(glm::vec3(3.5f, eye().y - 0.3f, -50.5f));
            keys = glm::length(d) > 0.15f ? (d.z > 0 ? "<W><LeftShift>" : "<S><LeftShift>") : "";
            return glm::length(d) <= 0.15f;
        });
        press("E");
        act("the door opens", 3, [this](float) { return find("Right Door").worldPosition().x > 0.95f; });
        walk({1.6f, 0, -49.2f});
        look({1.2f, 2.0f, -54});
        pause(0.4f);
        picture("12-door");
        walk({0, 0, -52.5f});
        walk({0, 0, -57});
        press("V");
        walk({0, 0, -62.75f});
        shoot("MouseLeft", "Mint Portal", {0, -10.4f, -68.5f});
        shoot("MouseRight", "Pink Portal", {0, 8, -59});
        look({0, -10.4f, -68});
        pause(0.2f);
        picture("13-down");
        press("V");
        act("fall", 4, [this](float) {
            const glm::vec3 off = flat(find("Mint Portal").worldPosition() - eye()), v = find("Player").get<vke::RigidBodyComponent>()->velocity;
            const float yaw = glm::radians(state.look.y);
            const glm::vec3 ahead(-std::sin(yaw), 0, -std::cos(yaw));
            const float wanted = glm::dot(off, ahead) * 2.5f - glm::dot(v, ahead);
            keys = eye().y > 2.2f || wanted > 0.2f ? "<W>" : wanted < -0.2f ? "<S>" : "";
            return eye().y < -3;
        });
        picture("14-falling");
        act("fly", 4, [this](float) {
            const glm::vec3 off = flat(find("Mint Portal").worldPosition() - eye());
            const glm::vec3 v = find("Player").get<vke::RigidBodyComponent>()->velocity;
            const float yaw = glm::radians(state.look.y);
            const float wanted = glm::dot(off, glm::vec3(-std::sin(yaw), 0, -std::cos(yaw))) * 2.5f - glm::dot(v, glm::vec3(-std::sin(yaw), 0, -std::cos(yaw)));
            keys = wanted > 0.2f ? "<W>" : wanted < -0.2f ? "<S>" : "";
            return eye().y > 4 && v.z < -15;
        });
        pause(0.22f);
        picture("15-flying");
        act("land on the far side", 4, [this](float) { return state.grounded && eye().z < -73; });
        pause(0.6f);
        walk({2.4f, 0, -82.2f});
        look({3.3f, 1.5f, -84});
        pause(0.8f);
        picture("16-cake");
        walk({0, 0, -82});
        act("dance", 3, [this](float) { return state.dancing; });
        pause(2.6f);
        picture("17-dance");
        pause(1.1f);
        picture("18-dance");
        pause(1.0f);
        picture("19-dance");
    }

    std::string folder, keys;
    std::vector<Step> steps;
    size_t step = 0;
    float elapsed = 0, total = 0;
    int failed = 0;
    bool trace = false;
};
