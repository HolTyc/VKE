Proving that the game works, with tests in `tests/*.cpp`.

```cpp
#include <vke/Test.hpp>

VKE_TEST(PlayerReachesPlatform) {
    load("scenes/main.scene");                  // without a path: the main scene
    hold("move_x", 1);                          // an action, -1 to 1
    run(0.6f);                                  // seconds of game time
    press("jump");                              // for one step
    run(0.8f);
    release("move_x");
    const float y = entity("Player").worldPosition().y;
    expect(y > -1, "stands on the platform, height " + std::to_string(y));
    shot("on-platform");                        // .vke/shots/on-platform.png
}
```

```sh
vke test                    # check, build, then every test
vke test Platform --json    # those with "Platform" in the name
```

- `entity(name)`, `scene()`, `session()`, `time()`, `input()` and `app()` give access to the running game. Scripts publish values for tests with `session().set("glow", glow)`. A missing entity fails the test.
- To read a live script, include its class with `#include "../scripts/Moth.hpp"`. Then use `auto* moth = entity("Player").script<Moth>()` and `expect(moth && moth->glow > 0, "the moth glows")`. Look it up again after `run()` or `load()`.
- A failed `expect` reports your text, the time, the positions of the entities the test asked for, and a picture.
- Call `frameRate(165);` before `run(1.f / 165);` to advance one screen frame. Rates range from 10 to 1000 fps and default to 60. Physics stays at 60 Hz. In multiplayer use the same rate on each player.
- `run(seconds)` rounds to the nearest frame. A positive duration below one frame produces a warning with the number of frames actually taken. Check `warnings` in the JSON report.
- Runs are repeatable: fixed steps, fixed seed, repeatable ids. Use `vke::random()` in scripts, never the clock or `rand()`.
- `press`, `hold` and `release` take an action or any binding, such as `press("Enter")` or `press("PadA")` for menus.
- `moveMouse(dx, dy)` queues relative motion in window pixels, positive right and down. Moves add together until the next step. The cursor starts at (0, 0) on `load()`. To click the center of the default 960×540 window, use `moveMouse(480, 270); press("MouseLeft"); run(1.f / 60);` with capture off.
- Do not move and describe in one call: in `expect(walk(), "at " + where())` the text may be built before the walk. Store the result first.
- A helper function shared by tests takes the test: `void walk(vke::Test& t) { t.hold("move_x", 1); t.run(1); }`, called with `walk(*this)`.
- Play with the same input a person has. A test that moves the player directly proves nothing.
- Write one test that finishes every level, and one for each bug you fix.
- A crash or an endless loop ends the test. The report names the script, hook and line.

## Quick experiments

`vke play --input run.json` needs no C++. It reports events, final positions, script values and warnings. See `vke schema timeline` for the event fields.

```json
{"duration": 3, "events": [
  {"at": 0.0, "hold": "move_x", "value": 1},
  {"at": 0.2, "moveMouse": [100, -50]},
  {"at": 0.6, "press": "jump"},
  {"at": 1.0, "shot": "mid-jump"},
  {"at": 1.4, "release": "move_x"}]}
```

Each event has a time in seconds and one operation. Use separate events at the same time to move and press a mouse button. Advance at least one step before taking a picture of the result. The same file works with `vke shot --input run.json`.

## Pictures

```sh
vke shot --out now.png                 # the main scene as the game shows it
vke shot --at 2.5 --entity Player      # after 2.5 seconds, framed on one entity
vke shot --width 1920 --height 1080    # 960x540 otherwise, up to 4096
vke shot --debug                       # with names and colliders
vke shot --view all                    # front, side and top
```

Look at the picture after every visible change. Tests cannot tell whether it looks good.
