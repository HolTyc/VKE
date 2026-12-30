# Candle Crypt

Description from the owner. Fill in the rest of this file while you work.

A short first-person game in 3D. You wake up in an old crypt with a candle and have to get out. Three connected levels lead upwards: the tombs, the flooded hall, the bell tower. Skeletons walk around. They cannot stand still light, but they hunt what moves: if one sees you, it follows you, up and down stairs and around corners, until it loses you. If it catches you, you start the level again.

- In each level you look for something that opens the way to the next one, such as a key, a lever or a counterweight. Doors, stairs and at least one moving platform are part of it.
- The skeletons are animated: they stand, walk, run and grab, with smooth changes between them. They find their way through the level by themselves.
- Candle light with shadows, a few torches, mist or dust in the air, one glass or water surface. Dark, but you can always see where to go.
- Textured models. Models with a free license (CC0) are in `assets/models/`. More can be made with a script.
- A title and an ending. Keyboard with mouse, and gamepad.
- Five to ten minutes for a new player, at 60 fps or more in 1920x1080.

# How it works now

Everything below was decided by the agent that built the game. Change what you do not like.

## The rule of the game

"They cannot stand still light, but they hunt what moves" became the main rule:

| You are | The dead |
| --- | --- |
| walking with the candle | see you from 13 m when they look your way, and hear steps from 2.6 m (running: 7.5 m) |
| standing still with the candle for 0.7 s | do not notice you. A hunter stops at 2.7 m, waits 4 s, gives up and goes away |
| without the candle (F / X) | notice you only within 4.5 m, but nothing holds them off |
| in the water, on the barge or the lift | do not follow. Water puts the candle out |

A skeleton that sees you is startled for 0.9 s, then runs at 3.7 m/s. You walk at 2.8 and run at 4.4. It follows until it
has not seen you for 4 s, searches the last place, and goes back to its round. If it grabs you, the level starts again.

## Levels

1. **The Tombs.** The key lies upstairs in the ossuary. Two stairs lead there. Taking it wakes the sleeper. Unlock the gate in the hall.
2. **The Flooded Hall.** The crank lies on the east gallery, the winch stands on the west gallery. It starts the barge over the pool.
3. **The Bell Tower.** The counterweight is on the third floor. With it you cannot run. Hang it on the hook beside the lift, ride up, ring the bell.

Then the morning, with your time and how often you were caught. A script that knows the way needs 4:20 for everything.

## Controls

WASD and mouse, Shift run, E use, F candle, Esc pause (mouse speed is there). Gamepad: sticks, LB or RT run, A use, X candle, Start pause.
There is no jump: nothing needs it.

## Files

- `art/levels.py` holds the floor plans and writes all scenes and prefabs. `art/kit.py` makes models and textures, `art/sounds.py` the sounds.
  Edits made in the editor are lost when `art/levels.py` runs again.
- `scripts/Skeleton.cpp` has the numbers of the table above, `scripts/Player.cpp` walking and candle, `scripts/Things.cpp` everything one uses.
- `tests/Crypt.cpp` plays each level and the whole game with the same actions a person has. The mouse itself is not tested.

## Known findings

`vke level` reports each `Way out` as unreachable, because it does not know that the gate opens and that barge and lift move. It
also reports the belfry's railings as partly inside its corner pillars, which is meant to be so.
