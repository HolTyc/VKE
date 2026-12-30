#include "Play.hpp"

// Green comes in the middle of a round, watches, and plays from the next one.
VKE_TEST(LateGuestWatchesThenPlays, players = 3) {
    load();
    if (player() == 0) HOST();
    if (player() == 1) {
        run(1);
        JOIN();
    }
    run(4 - time());
    if (player() == 0) press("accept");
    if (player() < 2) expect(UNTIL(PHASE == Fight, 10), "the fight begins");
    run(11 - time());
    if (player() == 2) JOIN();
    run(14 - time());
    expect(PHASE == Fight && N("round") == 1, "the first round is still going on");
    expect(NS("taken", 2) == 1, "Green has a color");
    expect(NS("here", 2) == 0 && NS("here", 0) == 1 && NS("here", 1) == 1, "but no character yet");
    if (player() == 2) {
        expect(session().get("watching", false), "Green watches");
        hold("move_x", 1); // and cannot do anything
        THROW(.3f);
        release("move_x");
        shot("watching");
    }
    run(15 - time());
    if (player() == 0) {
        WALK_Y(-2.9f);
        WALK_X(5.2f);
        WALK_Y(-1.4f);
        FACE("move_x", 1);
        while (PHASE == Fight && time() < 40) {
            if (NS("snow", 0) == 0) press("scoop");
            else THROW(.35f);
            run(1.1f);
        }
    }
    expect(UNTIL(PHASE == Fight && N("round") == 2, 45 - time()), "the second round begins");
    run(1);
    expect(NS("here", 2) == 1 && !session().get("watching", true), "Green plays");
    expect(NS("wins", 0) == 1, "the score of the first round counts");
    const float x = X(2);
    if (player() == 2) hold("move_x", 1);
    run(1);
    release("move_x");
    run(.6f);
    expect(X(2) > x + 2, "Green walks, and everybody sees it");
    shot("three");
}

// Blue's cable is pulled. The others go on without Blue and finish the round.
VKE_TEST(GuestDisappears, players = 3) {
    load();
    if (player() == 0) HOST();
    else {
        run(player() == 1 ? 1.f : 3.f);
        JOIN();
    }
    run(6 - time());
    if (player() == 0) press("accept");
    expect(UNTIL(PHASE == Fight, 10), "the fight begins");
    run(12 - time());
    expect(NS("here", 0) + NS("here", 1) + NS("here", 2) == 3, "three play");
    if (player() == 1) disconnect(false);
    run(20.5f - time());
    if (player() == 1) {
        expect(!network().inSession() && N("page") == 0, "Blue is back at the title");
        shot("lost");
        run(50 - time());
        return;
    }
    expect(NS("taken", 1) == 0 && NS("here", 1) == 0, "Blue is gone");
    expect(PHASE == Fight && N("round") == 1, "the round goes on");
    if (player() == 0) { // Green stands above the fountain, Red comes from the left
        WALK_X(-7);
        WALK_Y(2.3f);
        WALK_X(-3.6f);
        FACE("move_x", 1);
        while (PHASE == Fight && time() < 40) {
            if (NS("snow", 0) == 0) press("scoop");
            else THROW(.35f);
            run(1.1f);
        }
    }
    expect(UNTIL(PHASE == RoundOver, 41 - time()), "the round ends");
    run(.6f);
    expect(NS("wins", 0) == 1 && N("winner") == 0, "Red wins it");
    expect(UNTIL(PHASE == Fight && N("round") == 2, 12), "and the next round begins for two");
    run(50 - time());
}

// The host leaves the match. The guest is told and returns to the title.
VKE_TEST(HostLeaves, players = 2) {
    load();
    if (player() == 0) HOST();
    else {
        run(1);
        JOIN();
    }
    run(4 - time());
    if (player() == 0) press("accept");
    expect(UNTIL(PHASE == Fight, 10), "the fight begins");
    run(10 - time());
    if (player() == 0) {
        press("PadB"); // B builds walls here, and must never leave
        run(.8f);
        press("PadB");
        run(.8f);
        expect(network().inSession() && N("walls") == 1, "still here, with a wall");
        press("leave");
        run(.3f);
        expect(network().inSession(), "once is not enough");
        press("leave");
    }
    run(13 - time());
    expect(!network().inSession() && N("page") == 0, "both are at the title");
    if (player() == 1) {
        expect(!session().get("notice", std::string()).empty(), "the guest reads why");
        shot("host-left");
    }
}

// Alone: practice. The PIN of nobody leads back to the input.
VKE_TEST(WrongPin, players = 2) {
    load();
    run(.3f);
    if (player() == 0) return run(14);
    press("Down");
    run(.2f);
    press("accept");
    run(.4f);
    for (int d = 1; d <= 6; ++d) press("digit_9"), run(.1f);
    run(.3f);
    expect(N("page") == 2, "searching");
    expect(UNTIL(N("page") == 1, 10), "gives up and asks again");
    run(.3f);
    expect(!session().get("notice", std::string()).empty(), "and says why");
    shot("wrong-pin");
    press("back");
    run(.3f);
    expect(N("page") == 0, "back at the title");
    run(14 - time());
}

// A full square: four play at once, the fifth guest can only watch.
VKE_TEST(FourPlayAndOneWatches, players = 5) {
    load();
    if (player() == 0) HOST();
    else {
        run(.5f + player());
        JOIN();
    }
    run(8 - time());
    shot("full-lobby");
    if (player() == 0) press("accept");
    expect(UNTIL(PHASE == Countdown, 5), "the match starts");
    run(1);
    shot("countdown");
    expect(UNTIL(PHASE == Fight, 10), "the fight begins");
    run(14 - time());
    if (player() == 4) expect(N("me") == -1 && session().get("watching", false), "the fifth watches");
    else expect(N("me") == player(), "everybody has a color of their own");
    if (player() == 0) { // Red walks close to the fir and aims
        WALK_X(-6.8f);
        FACE("move_x", 1);
        hold("throw", 1);
    }
    if (player() == 1) { // Blue builds downwards, so that the wall lies flat
        FACE("move_x", -1);
        run(.2f);
        FACE("move_y", 1);
        press("build");
    }
    if (player() == 2) { // Green comes down, throws at Gold and hits the fountain
        FACE("move_y", -1);
        THROW(.9f);
    }
    if (player() == 3) {
        run(.6f);
        press("scoop");
        run(.3f);
    }
    run(15.4f - time());
    shot("busy");
    run(16.5f - time());
    release("throw");
    run(17.5f - time());
    expect(NS("snow", 0) == 2, "Red threw one");
    expect(NS("snow", 1) == 1 && N("walls") == 1, "Blue built a wall");
    expect(NS("snow", 2) == 2 && NS("hits", 3) == 0, "Green's ball ended at the fountain");
    expect(NS("snow", 3) == 6, "Gold scooped");
}

// The PIN can be entered with a stick or the arrows alone.
VKE_TEST(PinWithStick, players = 2) {
    load();
    if (player() == 0) HOST();
    run(1 - time());
    if (player() == 1) {
        press("Down");
        run(.2f);
        press("PadA");
        run(.4f);
        for (int d = 1; d <= 6; ++d) {
            for (int k = 0; k < d; ++k) {
                hold("move_y", 1);
                run(.05f);
                release("move_y");
                run(.05f);
            }
            if (d == 6) break;
            hold("move_x", 1);
            run(.05f);
            release("move_x");
            run(.05f);
        }
        press("PadA");
        expect(UNTIL(network().inSession(), 5), "joined");
    }
    run(9 - time());
    expect(N("page") == 3 && network().peers().size() == 1, "both are in the lobby");
}
