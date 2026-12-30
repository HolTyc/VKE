#include "Play.hpp"

// Blue builds a wall towards Red. It stops three snowballs, crumbles, and the next one gets through.
VKE_TEST(WallStopsAndCrumbles, players = 2) {
    load();
    if (player() == 0) HOST();
    else {
        run(1);
        JOIN();
    }
    run(4 - time());
    if (player() == 0) press("accept");
    expect(UNTIL(PHASE == Fight, 10), "the fight begins");
    const float start = std::ceil(time()) + 1;
    run(start - time());
    if (player() == 0) {
        press("scoop"); // three more, six in all
        run(1.1f);
        WALK_Y(-2.9f);
        WALK_X(4.9f);
        WALK_Y(-1.4f);
        FACE("move_x", 1);
    } else {
        FACE("move_x", -1);
        press("build");
        run(1.5f);
        expect(NS("snow", 1) == 1, "a wall costs two snowballs");
    }
    run(start + 9 - time());
    expect(N("walls") == 1, "one wall stands");
    expect(entity("Look").transform().scale.y > 2, "and everybody sees it at its full height");
    shot("wall-whole");
    for (int k = 1; k <= 3; ++k) {
        if (player() == 0) THROW(.4f);
        run(start + 9 + k * 2 - time());
        expect(NS("hits", 1) == 0, "the wall stops ball " + std::to_string(k));
        expect(N("walls") == (k < 3 ? 1 : 0), "after ball " + std::to_string(k) + " there are " + std::to_string(N("walls")) + " walls");
        if (k == 2) shot("wall-cracked");
    }
    if (player() == 0) THROW(.4f);
    run(start + 17.5f - time());
    expect(NS("hits", 1) == 1, "without the wall the ball hits");
    expect(PHASE == Fight, "one hit does not end the round");
}

// One can throw over the wall right in front of oneself.
VKE_TEST(ThrowOverOwnWall, players = 2) {
    load();
    if (player() == 0) HOST();
    else {
        run(1);
        JOIN();
    }
    run(4 - time());
    if (player() == 0) press("accept");
    expect(UNTIL(PHASE == Fight, 10), "the fight begins");
    const float start = std::ceil(time()) + 1;
    run(start - time());
    if (player() == 0) {
        WALK_Y(-2.9f);
        WALK_X(4.9f);
        WALK_Y(-1.4f);
        FACE("move_x", 1);
        press("build");
    }
    run(start + 9 - time());
    expect(N("walls") == 1, "Red has a wall");
    if (player() == 0) THROW(.4f);
    run(start + 11 - time());
    expect(N("walls") == 1 && NS("hits", 1) == 1, "the ball flew over the wall and hit Blue");
}
