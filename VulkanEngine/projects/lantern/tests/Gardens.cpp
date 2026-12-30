#include "Pilot.hpp"

namespace {
struct Keys { const char *right, *left, *up, *down; };
const Keys Arrows{"Right", "Left", "Up", "Down"}, Letters{"D", "A", "W", "S"}, Stick{"LeftStickRight", "LeftStickLeft", "LeftStickUp", "LeftStickDown"},
    Cross{"PadRight", "PadLeft", "PadUp", "PadDown"};

float glow(vke::Test& t) { return t.entity("Glow bar").get<vke::UIComponent>()->value; }
bool burns(vke::Test& t, int n) { return t.entity("Lantern " + std::to_string(n)).get<vke::ParticleEmitterComponent>()->emitting; }

void steer(vke::Test& t, const Keys& keys, glm::ivec2 way) {
    way.x > 0 ? t.hold(keys.right, 1) : t.release(keys.right);
    way.x < 0 ? t.hold(keys.left, 1) : t.release(keys.left);
    way.y > 0 ? t.hold(keys.up, 1) : t.release(keys.up);
    way.y < 0 ? t.hold(keys.down, 1) : t.release(keys.down);
}

// Flies until `done`, or fails after `limit` seconds.
bool fly(vke::Test& t, Pilot& pilot, const Keys& keys, glm::vec3 to, float limit, const std::function<bool()>& done) {
    if (!pilot.plan(t.entity("Moth").worldPosition(), to)) return false;
    const float end = t.time() + limit;
    bool replan = false;
    int steps = 0;
    while (t.time() < end && !done()) {
        const glm::vec3 here = t.entity("Moth").worldPosition();
        glm::ivec2 way = pilot.keys(here);
        // Like a person: do not fly into a bat, wait or step back until it has passed.
        for (int i = 1; i <= 3; ++i) {
            const auto* bat = t.scene().findByName("Bat " + std::to_string(i));
            if (!bat) continue;
            const glm::vec3 d = bat->worldPosition() - here;
            const float distance = glm::length(d);
            if (distance < 2.0f) way = {d.x > 0.4f ? -1 : d.x < -0.4f ? 1 : 0, d.y > 0.4f ? -1 : d.y < -0.4f ? 1 : 0}, replan = true;
            else if (distance < 3.0f && way.x * d.x + way.y * d.y > 0) way = {0, 0};
        }
        if (replan && way != glm::ivec2(0)) if (++steps % 15 == 0) pilot.plan(here, to), replan = false;
        steer(t, keys, way);
        t.run(1 / 30.f);
    }
    steer(t, keys, {0, 0});
    return done();
}

struct Stop { int lantern; bool light = true; };

// Lights the lanterns in this order, resting at each, and leaves through the gate.
void finish(vke::Test& t, const Keys& keys, const std::vector<Stop>& stops, const std::string& name, const std::string& nextEntity, float nextX) {
    t.run(0.8f);
    Pilot pilot(t.entity("Hedges"));
    float lowest = 1;
    for (const Stop& stop : stops) {
        const std::string lamp = "Lantern " + std::to_string(stop.lantern);
        const bool there = fly(t, pilot, keys, t.entity(lamp).worldPosition() + glm::vec3(0, 0.3f, 0), 12, [&] {
            lowest = std::min(lowest, glow(t));
            return glm::distance(t.entity("Moth").worldPosition(), t.entity(lamp).worldPosition()) < 1.1f && burns(t, stop.lantern);
        });
        t.expect(there, name + ": reaches and lights " + lamp + " with glow " + std::to_string(glow(t)));
        lowest = std::min(lowest, glow(t));
        for (int i = 0; i < 40 && glow(t) < 0.97f; ++i) t.run(0.1f);
        t.expect(glow(t) > 0.95f, name + ": rests at " + lamp);
    }
    t.shot(name + "-all-lit");
    t.run(1.5f);
    const glm::vec3 gate = t.entity("Gate").worldPosition();
    const float before = gate.x;
    const float end = t.time() + 12;
    pilot.plan(t.entity("Moth").worldPosition(), gate);
    while (t.time() < end && t.scene().findByName("Gate") && std::abs(t.scene().findByName("Gate")->worldPosition().x - before) < 0.1f) {
        steer(t, keys, pilot.keys(t.entity("Moth").worldPosition()));
        t.run(1 / 30.f);
        if (!t.scene().findByName("Moth")) break;
    }
    steer(t, keys, {0, 0});
    t.run(0.1f);
    t.expect(t.scene().findByName(nextEntity) != nullptr, name + ": the gate leads on");
    if (nextEntity == "Gate") t.expect(std::abs(t.entity("Gate").worldPosition().x - nextX) < 0.1f, name + ": leads to the right garden");
    vke::log(name + " done at " + std::to_string(t.time()) + ", lowest glow " + std::to_string(lowest));
}
}

namespace {
void hedgeCourt(vke::Test& t) { finish(t, Arrows, {{1}, {2}, {4}, {5}, {3}}, "garden1", "Gate", -11.5f); }
void batHollow(vke::Test& t) { finish(t, Stick, {{4}, {2}, {1}, {3}, {5}}, "garden2", "Gate", 2.5f); }
// With the wind around the garden. The stops at the end are lanterns that burn already.
void windward(vke::Test& t) { finish(t, Letters, {{7}, {5}, {2}, {4}, {1}, {3}, {6}, {3}, {1}, {4}}, "garden3", "Lettering", 0); }

std::string shownTime(vke::Test& t) {
    std::string text;
    for (int i = 1; i <= 5; ++i) {
        auto& digit = t.entity("Time " + std::to_string(i));
        if (digit.get<vke::SpriteComponent>()->color.a < 0.1f) continue;
        const std::string clip = digit.get<vke::SpriteAnimationComponent>()->clip;
        text += clip == "colon" ? ":" : clip;
    }
    return text;
}
}

VKE_TEST(FinishHedgeCourt) { load("scenes/garden1.scene"); hedgeCourt(*this); }
VKE_TEST(FinishBatHollow) { load("scenes/garden2.scene"); batHollow(*this); }
VKE_TEST(FinishWindward) { load("scenes/garden3.scene"); windward(*this); }

VKE_TEST(OneRoundFromTitleToEnd) {
    load();
    run(1.2f);
    press("Enter");
    run(1);
    const float start = time();
    hedgeCourt(*this);
    batHollow(*this);
    windward(*this);
    const float played = time() - start;
    run(1.5f);
    shot("end");
    const std::string text = shownTime(*this);
    const auto colon = text.find(':');
    expect(colon != std::string::npos, "the end shows a time, not " + text);
    const float total = std::stof(text.substr(0, colon)) * 60 + std::stof(text.substr(colon + 1));
    expect(std::abs(total - played) < 8, "the end shows " + text + " after " + std::to_string(played) + " seconds");
}

VKE_TEST(GlowRunsOutAndTheGardenStartsAgain) {
    load("scenes/garden1.scene");
    run(0.8f);
    Pilot pilot(entity("Hedges"));
    const bool lit = fly(*this, pilot, Cross, entity("Lantern 1").worldPosition(), 10, [&] { return burns(*this, 1); });
    expect(lit, "lights the first lantern with the direction pad");
    // Back and forth in the free part of the garden, far from every light.
    const auto home = entity("Moth").worldPosition();
    fly(*this, pilot, Cross, {-6.5f, 0.5f, 0}, 10, [&] { return glow(*this) < 0.3f; });
    fly(*this, pilot, Cross, {-13.5f, 0.5f, 0}, 10, [&] { return glow(*this) < 0.2f; });
    shot("low-glow");
    fly(*this, pilot, Cross, {-6.5f, 0.5f, 0}, 10, [&] { return glow(*this) < 0.02f; });
    run(1.2f);
    shot("faded");
    run(2.5f);
    expect(scene().findByName("Garden") != nullptr, "still in a garden");
    expect(!burns(*this, 1) && burns(*this, 0), "the lanterns are as at the beginning");
    expect(glow(*this) > 0.8f, "the glow is back, " + std::to_string(glow(*this)));
    expect(glm::distance(entity("Moth").worldPosition(), glm::vec3(-7.5f, -6.5f, 0)) < 1.5f, "the moth is back at the start");
    (void)home;
}

VKE_TEST(TooLittleGlowLightsNothing) {
    load("scenes/garden1.scene");
    run(0.8f);
    Pilot pilot(entity("Hedges"));
    // Wait next to the start until only a third is left, then try the first lantern.
    fly(*this, pilot, Arrows, {-12.5f, 3.5f, 0}, 10, [&] { return entity("Moth").worldPosition().y > 3; });
    for (int i = 0; i < 300 && glow(*this) > 0.33f; ++i) run(0.05f);
    fly(*this, pilot, Arrows, entity("Lantern 1").worldPosition(), 1.2f, [] { return false; });
    expect(glm::distance(entity("Moth").worldPosition(), entity("Lantern 1").worldPosition()) < 1.1f, "touches the lantern");
    expect(!burns(*this, 1), "it stays dark");
}

VKE_TEST(HedgesStopTheMoth) {
    load("scenes/garden1.scene");
    run(0.5f);
    hold("Right", 1);
    run(2);
    const float x = entity("Moth").worldPosition().x;
    expect(x > -6 && x < -5.3f, "stands at the hedge, x " + std::to_string(x));
}

VKE_TEST(BatTakesGlow) {
    load("scenes/garden2.scene");
    run(0.8f);
    Pilot pilot(entity("Hedges"));
    const auto toLantern = [&](int n) { fly(*this, pilot, Arrows, entity("Lantern " + std::to_string(n)).worldPosition(), 12, [&] { return burns(*this, n); }); run(2.5f); };
    toLantern(4);
    // Waits on the route of the first bat.
    pilot.plan(entity("Moth").worldPosition(), {8.5f, -0.5f, 0});
    float before = 1, drop = 0;
    for (int i = 0; i < 300 && drop < 0.1f; ++i) {
        steer(*this, Arrows, pilot.keys(entity("Moth").worldPosition()));
        run(1 / 30.f);
        drop = std::max(drop, before - glow(*this));
        if (i % 6 == 0) before = glow(*this);
    }
    shot("bat");
    expect(drop > 0.1f, "the bat takes glow, " + std::to_string(drop));
}

VKE_TEST(WindPushes) {
    load("scenes/garden3.scene");
    run(0.5f);
    hold("Right", 1);
    run(0.8f);
    const float with = entity("Moth").worldPosition().x;
    run(0.5f);
    const float fast = (entity("Moth").worldPosition().x - with) / 0.5f;
    release("Right");
    hold("Left", 1);
    run(0.6f);
    const float back = entity("Moth").worldPosition().x;
    run(0.4f);
    const float slow = (back - entity("Moth").worldPosition().x) / 0.4f;
    shot("wind");
    expect(fast > 6.5f && slow < 3.5f && slow > 0.5f, "with the wind " + std::to_string(fast) + ", against it " + std::to_string(slow));
}
