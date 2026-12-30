#include "Bot.hpp"

VKE_TEST(TitleStartsTheGame) {
    load();
    run(1.5f);
    shot("title");
    press("Enter");
    run(2);
    expect(session().get("level", std::string()) == "scenes/level1.scene", "Enter starts the first level");
}

VKE_TEST(FinishTombs) {
    load("scenes/level1.scene");
    Bot b(*this);
    const bool done = playTombs(b);
    b.ok(done, "gets from the grave to the stairs");
}

VKE_TEST(FinishHall) {
    load("scenes/level2.scene");
    Bot b(*this);
    const bool done = playHall(b);
    b.ok(done, "gets over the water");
}

VKE_TEST(FinishTower) {
    load("scenes/level3.scene");
    Bot b(*this);
    const bool done = playTower(b);
    b.ok(done, "rings the bell");
}

VKE_TEST(WholeGame) {
    load();
    run(1.5f);
    press("Enter");
    run(1.5f);
    Bot b(*this);
    const bool one = playTombs(b);
    b.ok(one, "finishes the tombs");
    const bool two = playHall(b);
    b.ok(two, "finishes the hall");
    const bool three = playTower(b);
    b.ok(three, "finishes the tower");
    expect(session().get("finished", false), "sees the ending");
    expect(session().get("deaths", 0) == 0, "was never caught");
    run(3);
    shot("ending");
    press("Enter");
    run(2);
    expect(scene().findByName("Start") != nullptr, "the ending leads back to the title");
}

// Walks up and down until this skeleton hunts.
static bool provoke(Bot& b, const std::string& who, glm::vec3 a, glm::vec3 c, float seconds = 60) {
    const float until = b.t.time() + seconds;
    while (b.t.time() < until) for (const auto& p : {a, c}) {
        const float left = until - b.t.time();
        for (float s = 0; s < 1.2f && left > 0; s += 1 / 60.f) {
            if (b.mood(who) == "hunt") return true;
            b.t.hold("move_y", std::abs(b.turn(p)) < 60 ? .6f : 0); b.t.run(1 / 60.f);
        }
    }
    return false;
}

VKE_TEST(SkeletonFollowsUpstairs) {
    load("scenes/level1.scene");
    Bot b(*this);
    const bool there = b.walk({{0, 7}, {0, 5}, {0, 3}, {2, 3}, {3, 3.5f}, {4, 5}, {5.6f, 5}});
    b.ok(there, "reaches the corridor");
    b.careful = false;
    b.ok(provoke(b, "Digger", cell(5.7f, 5), cell(6.3f, 5)), "the digger sees the light");
    b.ok(b.walk({{6, 5}, {6, 4}, {6, 2}, {6.4f, 1.4f}, {8.4f, 1.6f}}, true), "runs up the stairs and hides beside the altar");
    b.still();
    b.ok(b.feet().y > 3.9f, "is upstairs");
    const bool found = b.wait(15, [&] { return b.distance("Digger") < 3.2f; });
    shot("found-upstairs");
    b.ok(found && entity("Digger").worldPosition().y > 4, "the skeleton comes up the stairs after the player");
    run(1);
    b.ok(!session().get("caught", false), "but the still light holds it off");
    hold("move_y", 1);                                          // the light moves, and that is that
    const bool caught = b.wait(6, [&] { return session().get("caught", false); });
    release("move_y");
    b.ok(caught, "it grabs the player who moves");
    run(.6f);
    shot("caught");
}

VKE_TEST(SkeletonFindsPlayerBehindCorner) {
    load("scenes/level1.scene");
    Bot b(*this);
    b.careful = false;
    b.ok(b.walk({{0, 7}, {0, 5}, {0, 3}, {1.5f, 3}}), "reaches the hall");
    b.ok(provoke(b, "Watcher", cell(1.7f, 3), cell(1.3f, 3)), "the watcher sees the light");
    b.ok(b.walk({{0, 3}, {0, 4.6f}}, true), "runs round the corner into the corridor");
    b.still();
    b.ok(b.distance("Watcher") > 3, "it is not there yet");
    b.ok(b.wait(12, [&] { return b.distance("Watcher") < 3.1f; }), "it comes round the corner");
    run(.5f);
    shot("behind-the-corner");
    b.ok(b.wait(10, [&] { return b.mood("Watcher") == "round"; }), "and gives up before a light that stays still");
    expect(!session().get("caught", false), "nobody is caught");
}

VKE_TEST(CaughtStartsLevelAgain) {
    load("scenes/level1.scene");
    Bot b(*this);
    b.careful = false;
    const glm::vec3 start = entity("Player").worldPosition();
    b.walk({{0, 7}, {0, 5}, {0, 3}, {2, 3}, {3, 3}});
    provoke(b, "Watcher", cell(3, 3), cell(3, 5));
    hold("move_y", .4f);
    const bool caught = b.wait(12, [&] { return session().get("caught", false); });
    release("move_y");
    b.ok(caught, "walking on with a hunter behind gets one caught");
    run(3.5f);
    expect(session().get("deaths", 0) == 1, "it is counted");
    expect(session().get("level", std::string()) == "scenes/level1.scene" && !session().get("caught", true), "the level runs again");
    b.ok(glm::length(entity("Player").worldPosition() - start) < .3f, "the player wakes where the level begins");
}

VKE_TEST(DarkFigureIsHardToSee) {
    load("scenes/level1.scene");
    Bot b(*this);
    b.careful = false;
    press("candle");
    run(.3f);
    expect(!session().get("lit", true), "the candle is out");
    b.walk({{0, 7}, {0, 5}, {0, 3}});
    run(8);                                                     // the watcher walks its round in the hall, in plain view
    b.ok(b.mood("Watcher") == "round", "nobody notices a dark figure from afar");
    shot("dark");
    press("candle");
    run(.3f);
    expect(session().get("lit", false), "it burns again");
}

VKE_TEST(BargeCarriesPlayer) {
    load("scenes/level2.scene");
    Bot b(*this);
    // the same way as in FinishHall up to the barge
    b.ok(b.walk({{0, 9}, {0, 8}, {1, 8}, {3, 8}, {3, 7}, {5, 7}, {7, 7}, {7, 4}, {7, 3.25f}}), "gets to the crank");
    b.use(cell(7, 2.8f));
    b.ok(b.walk({{7, 4}, {7, 7}, {4, 7}, {1, 7}, {1, 4}, {1, 3.3f}}), "gets to the winch");
    b.use(cell(1, 3, .9f, -.2f));
    run(1);
    shot("gallery");
    b.ok(b.walk({{1, 4}, {1, 7}, {3, 7}, {3, 8}, {1, 8}, {0, 8}, {0, 9}, {4, 9}, {4, 7}}), "gets to the water");
    shot("shore");
    b.wait(40, [&] { return session().get("ferry", 1.f) < .01f && !session().get("ferry moves", true); });
    b.ok(b.to(cell(4, 6.11f)), "steps on");
    b.still();
    run(.5f);
    const glm::vec3 before = entity("Player").worldPosition() - entity("Barge").worldPosition();
    const float z = b.feet().z;
    expect(b.wait(20, [&] { return session().get("ferry", 0.f) > .5f; }), "it leaves");
    shot("barge");
    expect(b.wait(20, [&] { return session().get("ferry", 0.f) > .99f; }), "it arrives");
    const glm::vec3 after = entity("Player").worldPosition() - entity("Barge").worldPosition();
    b.ok(z - b.feet().z > 8.5f, "the player has crossed without a step");
    expect(glm::length(after - before) < .1f, "and stands on the same board, moved by " + std::to_string(glm::length(after - before)));
}

VKE_TEST(WaterTakesTheLightAndHasAWayOut) {
    load("scenes/level2.scene");
    Bot b(*this);
    b.ok(b.walk({{0, 9}, {4, 9}, {4, 7}, {4.9f, 7}, {4.9f, 5.8f}}), "walks into the pool");
    run(.5f);
    b.ok(session().get("wet", false) && !session().get("lit", true), "the candle is out");
    shot("pool");
    press("candle"); run(.3f);
    expect(!session().get("lit", true), "it cannot be lit in the water");
    b.ok(b.walk({{5, 5.2f}, {6, 5.2f}, {6, 7}}), "climbs the steps out of the pool");
    b.ok(b.feet().y > -.1f, "stands on dry ground");
    press("candle"); run(.3f);
    expect(session().get("lit", false), "the candle burns again");
}

VKE_TEST(PauseStopsTheDead) {
    load("scenes/level1.scene");
    run(3);
    press("pause");
    run(.2f);
    expect(session().get("paused", false), "Escape pauses");
    const glm::vec3 a = entity("Digger").worldPosition();
    run(3);
    shot("pause");
    expect(glm::length(entity("Digger").worldPosition() - a) < .05f, "nobody walks");
    press("Enter");                                             // the first button is "Go on"
    run(2.5f);
    expect(!session().get("paused", true), "the game goes on");
    expect(glm::length(entity("Digger").worldPosition() - a) > .3f, "and the dead walk again");
}
