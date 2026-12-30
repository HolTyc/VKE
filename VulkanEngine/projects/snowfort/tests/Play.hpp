#pragma once
// Plays with the actions a person has. Positions are only read, to know where to walk.
#include <vke/Test.hpp>

#include <cmath>
#include <string>

enum { Waiting, Countdown, Fight, RoundOver, MatchOver };

#define N(name) session().get(name, 0)
#define NS(name, slot) session().get(std::string(name) + std::to_string(slot), 0)
#define X(slot) session().get("x" + std::to_string(slot), 0.f)
#define Y(slot) session().get("y" + std::to_string(slot), 0.f)
#define PHASE N("phase")

// Runs until something is true. False after `limit` seconds.
#define UNTIL(condition, limit)                                                                                        \
    ([&] {                                                                                                             \
        const float end = time() + (limit);                                                                            \
        while (!(condition) && time() < end) run(1 / 60.f);                                                            \
        return bool(condition);                                                                                        \
    }())

// Walks to a place, first along x or first along y. Ends early when the round does.
#define WALK_X(tx)                                                                                                     \
    do {                                                                                                               \
        const float end = time() + 9;                                                                                  \
        while (std::abs(X(N("me")) - (tx)) > .12f && time() < end && PHASE == Fight) {                                 \
            hold("move_x", X(N("me")) < (tx) ? 1.f : -1.f);                                                            \
            run(1 / 60.f);                                                                                             \
        }                                                                                                              \
        release("move_x");                                                                                             \
        run(.1f);                                                                                                      \
    } while (0)
#define WALK_Y(ty)                                                                                                     \
    do {                                                                                                               \
        const float end = time() + 9;                                                                                  \
        while (std::abs(Y(N("me")) - (ty)) > .12f && time() < end && PHASE == Fight) {                                 \
            hold("move_y", Y(N("me")) < (ty) ? 1.f : -1.f);                                                            \
            run(1 / 60.f);                                                                                             \
        }                                                                                                              \
        release("move_y");                                                                                             \
        run(.1f);                                                                                                      \
    } while (0)
// Turns with a short step, then holds the throw button for some time.
#define FACE(axis, way)                                                                                                \
    do {                                                                                                               \
        hold(axis, way);                                                                                               \
        run(.1f);                                                                                                      \
        release(axis);                                                                                                 \
        run(.05f);                                                                                                     \
    } while (0)
#define THROW(seconds)                                                                                                 \
    do {                                                                                                               \
        hold("throw", 1);                                                                                              \
        run(seconds);                                                                                                  \
        release("throw");                                                                                              \
        run(.1f);                                                                                                      \
    } while (0)

// The title screen, used as a person would: "Host a game", or "Join a game" and the PIN.
#define HOST()                                                                                                         \
    do {                                                                                                               \
        run(.5f);                                                                                                      \
        press("accept");                                                                                               \
        run(.5f);                                                                                                      \
        expect(network().inSession(), "hosting after pressing the first button");                                      \
    } while (0)
#define JOIN()                                                                                                         \
    do {                                                                                                               \
        run(.3f);                                                                                                      \
        press("Down");                                                                                         \
        run(.2f);                                                                                              \
        press("accept");                                                                                               \
        run(.4f);                                                                                                      \
        expect(N("page") == 1, "the page for the PIN is open");                                                        \
        for (int d = 1; d <= 6; ++d) press("digit_" + std::to_string(d)), run(.1f);                                    \
        expect(UNTIL(network().inSession(), 5), "joined with the PIN");                                                \
    } while (0)
