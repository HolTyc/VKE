// Plays like a person: turns the view, walks forward, presses use, and holds still when it is hunted.
#pragma once
#include <vke/Test.hpp>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>

struct Bot {
    vke::Test& t;
    bool careful = true;          // holds still when a skeleton comes near
    int stops = 0;                // how often it did
    bool lost = false;            // caught, or the scene has changed

    explicit Bot(vke::Test& test) : t(test) {}

    vke::Entity* player() { return t.scene().findByName("Player"); }
    glm::vec3 feet() { auto* p = player(); return p ? p->worldPosition() - glm::vec3(0, .85f, 0) : glm::vec3(0); }
    std::string mood(const std::string& who) { return t.session().get(who + " mood", std::string()); }
    float distance(const std::string& who) { auto* s = t.scene().findByName(who); return s && player() ? glm::length(s->worldPosition() - player()->worldPosition()) : 1e9f; }
    static std::vector<std::string> dead() { return {"Watcher", "Digger", "Sleeper", "Monk", "Walker", "Ferryman", "Ringer", "Climber", "Keeper"}; }

    bool hunted(float range) {
        for (const auto& s : dead()) { const auto m = mood(s); if ((m == "hunt" || m == "hold") && distance(s) < range) return true; }
        return false;
    }

    std::string where() {
        auto f = feet(); char s[96]; std::snprintf(s, sizeof s, "at cell %.2f, %.2f, height %.2f after %.0f s", f.x / 4, f.z / 4, f.y, t.time());
        std::string r = s; for (const auto& d : dead()) if (!mood(d).empty() && distance(d) < 1e8f) r += ", " + d + " " + mood(d) + " " + std::to_string(int(distance(d))) + " m";
        return r + ", held still " + std::to_string(stops) + " times";
    }

    /// Like expect(), and tells where everybody is when it fails.
    void ok(bool fine, const std::string& what) { t.expect(fine, what + ", " + where()); }

    void still() { t.hold("move_y", 0); t.hold("look_x", 0); t.release("run"); }

    /// Turns towards a place. Returns how many degrees are left.
    float turn(glm::vec3 place) {
        const glm::vec3 way = place - player()->worldPosition();
        const float want = glm::degrees(std::atan2(-way.x, -way.z)), left = std::remainder(want - t.session().get("yaw", 0.f), 360.f);
        const float rate = std::clamp(left * 9.f, -150.f, 150.f) / 150.f;
        t.hold("look_x", -std::copysign(std::sqrt(std::abs(rate)), rate));
        return left;
    }

    /// Walks in straight lines over cells of a level (column, row). False when it did not get there.
    bool walk(std::initializer_list<glm::vec2> cells, bool run = false) {
        for (const auto& c : cells) if (!to({c.x * 4, 0, c.y * 4}, run)) return false;
        return true;
    }

    bool to(glm::vec3 place, bool run = false, float near = .45f) {
        float spent = 0; const auto* before = player();
        const float began = t.time();
        while (spent < 60 && t.time() - began < 150) {
            if (!player() || player() != before || t.session().get("caught", false)) { lost = true; still(); return false; }
            const glm::vec3 way = place - player()->worldPosition();
            if (glm::length(glm::vec2(way.x, way.z)) < near) { still(); return true; }
            if (careful && hunted(8)) { hide(); }
            if (!player()) { lost = true; return false; }
            const float left = turn(place);
            if (run) t.hold("run");
            t.hold("move_y", std::abs(left) < 50 ? 1 : 0);
            t.run(1 / 60.f); spent += 1 / 60.f;
        }
        still();
        return false;
    }

    /// Stands still until the dead have given up.
    void hide() {
        ++stops; still();
        for (int i = 0; i < 60 * 12 && player() && hunted(10); ++i) t.run(1 / 60.f);
        t.run(.6f);
    }

    /// Looks at something and presses use.
    void use(glm::vec3 place) {
        for (int i = 0; i < 90 && player() && std::abs(turn(place)) > 3; ++i) t.run(1 / 60.f);
        still(); t.run(.1f); t.press("use"); t.run(.2f);
    }

    bool wait(float seconds, auto&& until) {
        for (float s = 0; s < seconds; s += 1 / 60.f) { if (until()) return true; t.run(1 / 60.f); }
        return until();
    }
};

inline glm::vec3 cell(float c, float r, float dx = 0, float dz = 0) { return {c * 4 + dx, 0, r * 4 + dz}; }

inline bool playTombs(Bot& b) {
    vke::Test& t = b.t;
    t.run(1);
    if (!b.walk({{0, 7}, {0, 5}, {0, 3}, {2, 3}, {3, 3.5f}, {4, 5}, {6, 5}, {6, 4}, {6, 2}, {7, 1.6f}})) return false;
    b.to(cell(7.5f, 1.25f)); b.use(cell(7.5f, .8f));
    t.expect(t.session().get("key", false), "holds the key");
    if (!b.walk({{7, 2}, {6, 2}, {6, 4}, {6, 5}, {4, 5}, {4, 4}, {4, 2.95f}})) return false;
    b.use(cell(4, 2.5f));
    t.expect(t.session().get("gate open", false), "the gate opens");
    t.run(2.2f);
    b.walk({{4, 2}, {4, 0}});
    return b.wait(4, [&] { return t.session().get("level", std::string()) == "scenes/level2.scene"; });
}

inline bool playHall(Bot& b) {
    vke::Test& t = b.t;
    t.run(1);
    if (!b.walk({{0, 9}, {0, 8}, {1, 8}, {3, 8}, {3, 7}, {5, 7}, {7, 7}, {7, 4}, {7, 3.25f}})) return false;
    b.use(cell(7, 2.8f));
    t.expect(t.session().get("crank", false), "holds the crank");
    if (!b.walk({{7, 4}, {7, 7}, {4, 7}, {1, 7}, {1, 4}, {1, 3.3f}})) return false;
    b.use(cell(1, 3, .9f, -.2f));
    t.expect(t.session().get("barge on", false), "the winch turns");
    if (!b.walk({{1, 4}, {1, 7}, {3, 7}, {3, 8}, {1, 8}, {0, 8}, {0, 9}, {4, 9}, {4, 7}})) return false;
    b.wait(40, [&] { return t.session().get("ferry", 1.f) < .01f && !t.session().get("ferry moves", true); });
    if (!b.to(cell(4, 6.11f))) return false;
    if (!b.wait(20, [&] { return t.session().get("ferry", 0.f) > .99f && !t.session().get("ferry moves", true); })) return false;
    if (!b.walk({{4, 3}, {4, 2}, {4, 0}})) return b.t.session().get("level", std::string()) == "scenes/level3.scene";
    return b.wait(4, [&] { return t.session().get("level", std::string()) == "scenes/level3.scene"; });
}

inline bool playTower(Bot& b) {
    vke::Test& t = b.t;
    t.run(1);
    if (!b.walk({{0, 4}, {0, 3}, {0, 1}, {0, 0}, {1, 0}, {3, 0}, {3, 1}, {1, 1}, {0, 1}, {.12f, .12f}})) return false;
    b.use(cell(0, 0, -.6f, -.6f));
    t.expect(t.session().get("weight", false), "carries the counterweight");
    if (!b.walk({{0, 1}, {1, 1}, {3, 1}, {3, 0}, {1, 0}, {0, 0}, {0, 1}, {0, 3}, {0, 4}, {1, 4}, {2, 3}, {3, 2}, {3, 1.6f}})) return false;
    b.use(cell(3, 1, 0, 1.1f));
    t.expect(t.session().get("lift on", false), "the counterweight hangs");
    if (!b.to(cell(2, 2), false, .3f)) return false;
    t.run(.3f);
    const glm::vec3 before = b.player()->worldPosition() - t.entity("Lift").worldPosition();
    if (!b.wait(25, [&] { return t.session().get("ferry", 0.f) > .995f && !t.session().get("ferry moves", true); })) return false;
    b.ok(b.feet().y > 11.9f && glm::length(b.player()->worldPosition() - t.entity("Lift").worldPosition() - before) < .1f, "the lift carries the player 12 m up");
    t.shot("belfry");
    if (!b.to(cell(2, 1.3f))) return false;
    for (int i = 0; i < 40; ++i) { b.turn(cell(2, 1, 0, -.4f)); t.run(1 / 60.f); }
    b.still(); t.shot("bell");
    b.use(cell(2, 1, 0, -.4f));
    t.expect(t.session().get("rung", false), "the bell rings");
    return b.wait(8, [&] { return t.session().get("finished", false); });
}
