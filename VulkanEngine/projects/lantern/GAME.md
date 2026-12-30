# Lantern Moth

Description from the owner. Fill in the rest of this file while you work.

A small 2D arcade puzzle game. You are a moth in a dark garden at night, seen from above. Lanterns are scattered around, and most are out. You carry a glow that fades while you fly. Resting at a burning lantern fills it up. Touching an unlit lantern lights it and costs a part of the glow. When every lantern of a garden burns, the gate opens and leads to the next one. If the glow runs out, the garden starts again.

- Three gardens. Each brings one new idea: first hedges as walls, then a bat that patrols and takes glow when it touches you, then wind that pushes you in places.
- A title with a start button, and an end screen with the total time.
- The moth is animated, and so is the bat. The remaining glow is visible at a glance, on the moth itself and as a bar.
- Keyboard and gamepad.
- It should feel calm but tense: warm light on dark blue and green, soft shapes, no text during play except the name of the garden.
- One round of all three gardens takes about two to four minutes for a new player.

## How it plays

- The moth flies at 5 units per second and loses 13% of its glow per second at full speed (14% in the third garden), about a third of that while it stays in one place. Thinking is cheap, flying is not.
- Lighting a lantern costs 35%. The mark on the bar shows this price. With less glow the lantern only sputters, and the bar turns red.
- Within 1.5 units of a burning lantern the glow returns in about 2.5 seconds. Without input the moth settles on the lamp, also in the wind.
- The puzzle is the order: from a full glow only some lanterns can be reached. A lantern lit on the way is the next place to rest.
- A bat takes 18% and pushes the moth away. After that the moth is safe for 1.3 seconds. Bats fly over hedges, the moth does not.
- Wind adds 3 units per second. With it the moth is four times as fast as against it.
- Without glow the moth falls, and the garden starts again with all lanterns as at the beginning. The time keeps running.

| Scene | New idea | Lanterns to light | An order that works |
| --- | --- | --- | --- |
| `garden1.scene` Hedge Court | Hedges | 5 | 1, 2, 4, 5, 3 |
| `garden2.scene` Bat Hollow | Three bats | 5 | 4, 2, 1, 3, 5 |
| `garden3.scene` Windward | Wind around the garden, one bat | 7 | 7, 5, 2, 4, 1, 3, 6 |

Keys: arrows or WASD, on a gamepad the left stick or the direction pad. R or Y restarts a garden, M or Start leads to the title, Escape closes the game.

## Decisions made without the owner

- The whole garden is always visible, because the route is the puzzle.
- Each garden begins with one burning lantern.
- The name of a garden appears on the first visit only, not after a failed attempt.
- The total time includes failed attempts. It is not saved after the game closes.
- The controls are one line on the title, so nothing has to be explained during play.
- There is no pause. A moth at a burning lantern is safe, except from bats that pass by.

## How it is built

- The hedges are the tilemap `Hedges` of each scene. It is invisible and only collides. `python3 art/make_art.py garden1` paints the garden and the light of its lanterns from the scene. Run it again after moving a hedge, a lantern or the gate.
- A lantern burns when `emitting` of its particles is on. To begin with another burning lantern, switch this on in the scene.
- `scripts/Shared.hpp` lists what the scripts exchange through `session()`. The numbers above are properties of the script `Moth`, except the price of a lantern, which is `LanternCost` in `Shared.hpp` and drawn into `assets/bar_frame.png`.
- `tests/Pilot.hpp` finds the way through the hedges for the tests and presses only direction keys.

## Open

- The owner has to judge difficulty, sound and the feeling of flying. Tests prove only that it works.
