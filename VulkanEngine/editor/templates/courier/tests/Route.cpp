#include <vke/Test.hpp>

using vke::UIComponent;

namespace {
// The sound that is being played, which changes when it starts anew.
const vke::AudioVoice* music(vke::Test& test) {
    const auto* source = test.entity("Music").get<vke::AudioSourceComponent>();
    test.expect(source->playing(), "the music plays");
    return source->voice.get();
}
} // namespace

VKE_TEST(ClickStart) {
    load();
    moveMouse(322, 274); // Center of Start in the 960 × 540 playtest window.
    run(1.f / 60);
    expect(entity("Start").get<UIComponent>()->hovered, "Mouse reaches Start");
    press("MouseLeft");
    run(.1f);
    expect(entity("Route").get<UIComponent>()->text.starts_with("01"), "Click starts the first delivery");
}

// The entire trip uses the same keys as a human. No direct moves or scene
// loads after the title, so a broken gap, trigger or button fails the test.
VKE_TEST(NightShift) {
    load();
    run(.1f);
    shot("title");
    const auto* tune = music(*this);
    expect(entity("Start").get<UIComponent>()->focused, "The title has keyboard focus");
    press("Enter");
    run(.1f);

    const float takeOff[3][3]{{7.1f}, {6.1f, 15.1f}, {5.1f, 13.1f, 22.1f}};
    hold("move_x");
    for (int level = 1; level <= 3; ++level) {
        const auto id = entity("Courier").id();
        const auto title = entity("Route").get<UIComponent>()->text;
        expect(title.starts_with("0" + std::to_string(level)), "Expected route " + std::to_string(level));
        int jumped = 0;
        bool followed = false;
        for (int frame = 0; frame < 480 && scene().find(id); ++frame) {
            const auto& player = *scene().find(id);
            if (jumped < level && player.worldPosition().x >= takeOff[level - 1][jumped]) {
                expect(player.get<vke::RigidBodyComponent>()->grounded, title + " needs enough runway");
                press("jump");
                ++jumped;
            }
            if (frame == 30) {
                const auto* animation = player.get<vke::SpriteAnimationComponent>();
                expect(animation && animation->clip == "run" && animation->frame() >= 2, "Running animation");
                expect(entity("Journey").get<UIComponent>()->value > 0, "Journey bar advances");
                expect(!entity("Fireflies").get<vke::ParticleEmitterComponent>()->particles.empty(), "Postbox lights");
            }
            const float x = entity("Camera").worldPosition().x;
            expect(x >= 7 && x <= entity("Postbox").worldPosition().x - 5.59f, "Camera stays inside route limits");
            followed |= x > 8;
            run(1.f / 60);
            if (level == 1 && frame == 86) shot("first-jump");
        }
        expect(!scene().find(id) && followed && jumped == level, "Reach postbox on " + title);
    }
    release("move_x");
    expect(entity("Summary").get<UIComponent>()->text.starts_with("Perfect shift"), "Deliver all three stamps");
    expect(music(*this) == tune, "One tune accompanies the whole shift");
    shot("perfect-shift");
    press("PadA");
    run(.1f);
    expect(entity("Count").get<UIComponent>()->text == "0 / 3", "Replay clears the previous shift");
}

VKE_TEST(RetryRoof) {
    load("scenes/route2.scene");
    run(.1f);
    const auto* tune = music(*this);
    const auto id = entity("Courier").id();
    hold("move_x");
    run(2.1f);
    release("move_x");
    expect(!scene().find(id), "Missing the first jump should reload the scene");
    expect(entity("Route").get<UIComponent>()->text.starts_with("02"), "A retry stays in the same district");
    const auto retry = entity("Courier").id();
    press("restart");
    run(.1f);
    expect(!scene().find(retry), "Restart button reloads the route too");
    expect(music(*this) == tune, "The music does not start again with every attempt");
}
