# Snow Fort

Description from the owner. Fill in the rest of this file while you work.

A 2D snowball fight for 2 to 4 players over the network, seen from above, in a small village square at dusk.

- Everyone runs around, picks up snow and throws it. Holding the throw button longer throws farther. A thrower with no snow left has to scoop some up, which takes a moment and leaves them open.
- Players can build low walls from snow. A wall stops snowballs and crumbles after a few hits.
- Three hits and you are frozen until the round ends. The last one standing wins the round. First to three rounds wins the match, and then there is a rematch.
- A title screen where one player hosts and sees a PIN, and the others join with it. Someone who joins during a match watches until the next round starts. If a player disappears, the round goes on without them.
- Everybody has a color. It must always be clear who is who, who is frozen, how much snow you carry and what the score is.
- Characters are animated: standing, running, throwing, frozen.
- Keyboard and gamepad. Friendly and snowy, with warm windows around the square.

## The rules in numbers

| | |
| --- | --- |
| Snow | 3 snowballs at the start of a round, at most 6. Scooping takes 0.8 s, gives 3, and you cannot move meanwhile |
| Throwing | Charges for up to 0.9 s, from 2.2 to 10 units. You walk slowly while you aim. A ring shows where the ball lands |
| Aim | In the direction you walk. It bends by up to 13 degrees towards somebody who is almost in line |
| Wall | Costs 2 snowballs and 0.5 s, stands in front of you, falls after 3 hits. At most 5 for each player, then the oldest falls |
| Hits | 3 and you are frozen. After a hit you are safe for 0.9 s |
| Long rounds | After 90 s of fighting the next hit freezes, after 150 s the round is a draw |
| Match | First to 3 rounds. Anybody can press for the rematch |

All of these are properties of the scripts `Hero` and `Match`, or constants in `scripts/Game.hpp`.

## Controls

| | Keyboard | Gamepad |
| --- | --- | --- |
| Move | WASD or arrows | Left stick or cross |
| Throw, hold for farther | Space or J | A |
| Scoop | E or K | X |
| Wall | Q or L | B |
| Again, confirm | Enter | A |
| Back, twice to leave a match | Escape | B on the title, View (Back) in the match |

## Decisions made while building

- **You can throw over a wall that is right in front of you.** Everywhere else a wall stops every ball. Otherwise nobody
  would build one: it would mostly be in the builder's own way. An enemy who comes that close can do the same.
- **The thrower's computer decides what a ball hits**, the computer of the one who was hit whether it counts. With a slow
  connection you can be hit although you had just stepped aside. The other way round, good throws would go through people.
- **Walls belong to the host**, so they stay when their builder leaves.
- **Frozen players stay as ice** and stop snowballs. One can hide behind them.
- **Alone in the square one can practice.** Nothing counts there until a second player comes. If only one is left, the
  round is theirs, and practice starts again.
- **Without mouse aiming.** Everybody aims the same way, with keyboard and with gamepad.
- **A guest gets a color at once and plays from the next round.** A fifth guest can only watch.
- **Every color has its own hat**, so that nobody depends on telling red from green.
- Host leaves: everybody returns to the title and reads why.

## Files

`scenes/main.scene` is the title with the lobby, `scenes/square.scene` the match, and both use `prefabs/Village.prefab`.
`scripts/Match.cpp` holds the rules (the host decides), `Hero.cpp` the children, `Snow.cpp` balls, walls and weather,
`Hud.cpp` everything on top, `Menu.cpp` title and lobby. Pictures and sounds come from the scripts in `art/`.
