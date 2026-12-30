#include "Play.hpp"

VKE_TEST(FullMatchAndRematch, players = 2) {
    load();
    if (player() == 0) HOST();
    else {
        run(1);
        JOIN();
    }
    run(4 - time());
    shot("lobby");
    if (player() == 0) press("accept"); // Start
    expect(UNTIL(PHASE == Countdown, 5), "the match starts");
    expect(N("me") == player(), "everybody has a color");

    for (int round = 1; round <= 3; ++round) {
        expect(UNTIL(PHASE == Fight && N("round") == round, 12), "round " + std::to_string(round) + " begins");
        expect(NS("hits", 0) == 0 && NS("hits", 1) == 0, "everybody is warm again");
        if (player() == 0) { // Red walks around the fountain and throws until Blue is frozen
            WALK_Y(-2.9f);
            WALK_X(5.2f);
            WALK_Y(-1.4f);
            FACE("move_x", 1);
            for (int k = 0; k < 12 && PHASE == Fight; ++k) {
                if (NS("snow", 0) == 0) {
                    press("scoop");
                    run(1);
                    if (PHASE == Fight) expect(NS("snow", 0) == 3, "scooped three snowballs");
                    continue;
                }
                THROW(.35f);
                if (round == 1 && k == 0) shot("throw");
                run(1);
            }
        } else if (round == 2) { // Blue throws once, far too short
            THROW(.05f);
        }
        const int next = round < 3 ? RoundOver : MatchOver;
        expect(UNTIL(PHASE == next, 40), "round " + std::to_string(round) + " ends");
        run(.8f);
        expect(NS("wins", 0) == round && NS("wins", 1) == 0, "Red has " + std::to_string(round) + " rounds, not " + std::to_string(NS("wins", 0)));
        expect(NS("hits", 1) == 3, "Blue is frozen");
        shot("round" + std::to_string(round));
    }
    expect(N("winner") == 0, "Red wins the match");
    run(2);
    if (player() == 1) press("accept"); // the loser may ask for the rematch as well
    expect(UNTIL(PHASE == Countdown, 4), "the rematch starts");
    run(.5f);
    expect(NS("wins", 0) == 0 && NS("wins", 1) == 0, "the score is back at zero");
    expect(UNTIL(PHASE == Fight, 6), "and is played");
    expect(NS("hits", 1) == 0 && NS("snow", 1) == 3, "everybody starts afresh");
}

// Two careful players cannot make a round endless: after 90 seconds one hit is enough, after 150 it is a draw.
VKE_TEST(BitterColdEndsLongRounds, players = 2) {
    load();
    if (player() == 0) HOST();
    else {
        run(1);
        JOIN();
    }
    run(4 - time());
    if (player() == 0) press("accept");
    expect(UNTIL(PHASE == Fight, 10), "the fight begins");
    expect(UNTIL(session().get("cold", false), 95), "it gets cold");
    run(.5f);
    shot("cold");
    if (player() == 0) {
        WALK_Y(-2.9f);
        WALK_X(5.2f);
        WALK_Y(-1.4f);
        FACE("move_x", 1);
        THROW(.35f);
    }
    expect(UNTIL(PHASE == RoundOver, 15), "one hit ends the round");
    run(.6f);
    expect(NS("hits", 1) == 3 && NS("wins", 0) == 1, "Blue froze at once");
    expect(UNTIL(PHASE == Fight && N("round") == 2, 12), "the second round begins");
    expect(UNTIL(PHASE == RoundOver, 160), "nobody does anything, and it ends as well");
    run(.6f);
    expect(N("winner") == -1 && NS("wins", 0) == 1 && NS("wins", 1) == 0, "as a draw");
}
