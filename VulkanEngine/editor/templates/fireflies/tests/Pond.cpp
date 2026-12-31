#include <vke/Test.hpp>
#include "../scripts/Firefly.hpp"

#include <algorithm>
#include <vector>

// Each player is a process of its own and sees its own copy of the pond.
// Everything here goes through the keys and buttons people use.
namespace {

struct Game {
    vke::Test& test;

    // Player 0 hosts, the others type the PIN.
    void enter() {
        test.load();
        test.run(.1f);
        if (test.player() == 0) {
            test.press("Enter");
            return test.run(.1f);
        }
        test.run(.5f);
        for (const char* key : {"1", "2", "3", "4", "5", "6"}) {
            test.press(key);
            test.run(.1f);
        }
        for (int i = 0; i < 80 && !test.scene().findByName("Pond"); ++i) test.run(.1f);
        test.expect(test.network().peerId() == test.player(), "joined as player " + std::to_string(test.player()));
    }

    std::vector<vke::Entity*> all(const std::string& name) {
        std::vector<vke::Entity*> found;
        for (auto& e : test.scene().entities())
            if (e->name == name) found.push_back(e.get());
        return found;
    }

    vke::Entity& frog(int player) {
        for (auto* e : all("Frog"))
            if (e->get<vke::NetworkComponent>()->owner == player) return *e;
        throw std::runtime_error("No frog of player " + std::to_string(player));
    }

    int score(int player) {
        const auto& text = test.entity("Score " + std::to_string(player)).get<vke::UIComponent>()->text;
        return std::stoi(text.substr(text.rfind(' ')));
    }
    std::string text(const std::string& name) { return test.entity(name).get<vke::UIComponent>()->text; }

    void swim(const glm::vec3& to) {
        const auto way = to - frog(test.player()).worldPosition();
        test.hold("move_x", std::abs(way.x) > .15f ? std::copysign(1.f, way.x) : 0);
        test.hold("move_y", std::abs(way.y) > .15f ? std::copysign(1.f, way.y) : 0);
    }
    void stop() {
        test.release("move_x");
        test.release("move_y");
    }
    // Follows the nearest firefly.
    void hunt(float seconds) {
        for (float t = 0; t < seconds; t += .1f) {
            const auto me = frog(test.player()).worldPosition();
            auto flies = all("Firefly");
            const auto nearest = std::min_element(flies.begin(), flies.end(), [&](auto* a, auto* b) {
                return glm::distance(a->worldPosition(), me) < glm::distance(b->worldPosition(), me);
            });
            if (nearest != flies.end()) swim((*nearest)->worldPosition());
            else stop();
            test.run(.1f);
        }
        stop();
    }
};

} // namespace

VKE_TEST(Duel, players = 2) {
    Game game{*this};
    game.enter();
    run(3 - time()); // the same moment for both, however long joining took
    expect(game.all("Frog").size() == 2, "both frogs are here");
    for (auto* frog : game.all("Frog")) {
        const auto* label = frog->get<vke::UIComponent>();
        expect(label && label->follow == frog->uuid(), "each name follows its own frog");
        expect((label->text == "YOU") == (frog == &game.frog(player())), "only the local frog is YOU");
    }
    if (player() == 0) {
        auto* fly = entity("Firefly").script<Firefly>();
        expect(fly && fly->pond.get(scene()) == &entity("Pond"), "the host assigned the pond at spawn");
        const auto at = fly->worldToScreen(game.frog(0).worldPosition());
        expect(at && glm::distance(*at, glm::vec2(291, 205.2f)) < .1f, "the host starts above and left of center");
        expect(!entity("Pond").script<Firefly>(), "a missing script returns null");
    }
    for (auto* fly : game.all("Firefly")) {
        const auto* light = fly->get<vke::LightComponent>();
        expect(light && light->shadows && light->intensity > 1, "every firefly shines, for guests as well");
    }
    game.hunt(12);
    shot("duel");
    run(1.5f); // let the last changes arrive
    expect(game.score(0) + game.score(1) >= 4, "the frogs caught " + std::to_string(game.score(0) + game.score(1)));
    expect(game.all("Firefly").size() == 6, "a caught firefly is replaced");
}

VKE_TEST(BumpAndRematch, players = 2) {
    Game game{*this};
    game.enter();
    run(3 - time());
    // Player 1 swims up to the other frog and hops into it.
    const auto before = game.frog(0).worldPosition();
    if (player() == 1) {
        for (int i = 0; i < 60 && glm::distance(game.frog(1).worldPosition(), before) > 1.6f; ++i) {
            game.swim(before);
            run(.1f);
        }
        press("hop");
        run(.1f);
        game.stop();
    }
    run(9 - time());
    expect(glm::distance(game.frog(0).worldPosition(), before) > .4f, "the hop pushed the other frog");

    run(66 - time());
    expect(game.text("Clock") == "0:00" && entity("Winner").active(), "the round is over");
    expect(game.all("Firefly").empty(), "nothing is left to catch");
    if (player() == 0) shot("result");
    if (player() == 1) press("again"); // a guest asks, the host decides
    run(2);
    expect(!entity("Winner").active(), "a new round runs");
    expect(game.all("Frog").size() == 2, "one frog each");
}

VKE_TEST(LateAndLost, players = 3) {
    Game game{*this};
    if (player() == 2) run(9); // joins when the others have scored
    game.enter();
    if (player() < 2) game.hunt(8);
    run(13 - time());
    expect(game.all("Frog").size() == 3, "everyone sees three frogs");
    expect(game.score(0) + game.score(1) > 0, "the score so far");
    expect(game.all("Firefly").size() == 6, "the fireflies that are still there");

    if (player() == 1) {
        disconnect(false); // the cable is pulled
        run(8);
        expect(!network().inSession() && scene().findByName("Menu"), "back in the menu");
    } else {
        run(8);
        expect(game.all("Frog").size() == 2, "the lost frog is gone");
        expect(network().inSession() && game.text("Clock") != "0:00", "the others play on");
    }
}
