Measuring distances, seeing from several sides, and finding mistakes in a level.

One picture does not show depth. Ask for numbers, look from three sides, and let
`vke level` search for mistakes. Everything reads the scene file. With `--at 2` it
plays the game for two seconds first. All commands take `--json` and `--scene FILE`.

## Questions

```bash
vke ask distance Player Door    # centers, gap between surfaces, direction, what is between
vke ask size Table              # with children, and the size of the collider
vke ask below Lamp              # what is under it, how far, and how much of it is supported
vke ask below 3,10,-2           # the same for a place
vke ask visible                 # what the camera sees, and what hides the rest
vke ask visible Guard           # all around an entity
```

- Entities are names or ids. If several share a name, the answer lists their ids.
- +x is right, +y up, -z forward. One unit is about a meter.
- `gap` 0 means touching. A negative one means that one is inside the other.
- `below` says whether a surface has a collider. Without one, bodies fall through.
- `visible` gives angles from the middle of the view and `seen`, the part of a thing's
  bounds that is not hidden.

## Pictures

```bash
vke shot --view all             # front, side and top, cut open where a wall is in the way
vke shot --view top --cut 2.5   # only what is below y = 2.5. --cut off cuts nothing
vke shot --entity Player        # frames one entity, without what is in front of it
vke shot --from 2,1.5,4 --to 0,1,0 --fov 35  # 3D world coordinates, vertical degrees (defaults to primary lens)
vke shot --from 0,1,4 --to 0,1,0 --frames 10 --step .001,0,0 --out walk.png
vke shot --ids                  # a flat color and a label for each entity
vke shot --debug                # names and colliders
```

- A series captures 1 to 1000 frames at one game time, adding the world-space step to both endpoints each frame. Output starts at `walk-0000.png`. Use `--json` for the pose and lens of each frame.
- Pictures with `--view` have no perspective. `unitsPerPixel`, `center`, `right` and `up`
  in the JSON turn pixels into positions.
- `--ids` lists `name`, `color`, `pixels` and `box` (left, top, right, bottom) of
  everything in the picture, and the names of what is `hidden`. Black is empty.

## Mistakes in a level

```bash
vke level                             # exit code 1 if there are any
vke level --player Hero --speed 6 --jump 1.5   # jump: how high, in units
```

| Code | Meaning |
| --- | --- |
| `floating` | Touches nothing, and is no platform to stand on |
| `overlap` | A good part of one thing is inside another |
| `unreachable` | The player cannot walk or jump there, or to that trigger |
| `gap-too-wide` | The same, because the jump is too short. `measure` has the numbers |
| `player-start` | The player does not start on ground |
| `lift` | A lift with a `levelHint` leads to no ground |
| `hint` | A `levelHint` on something without a collider |

`assumed` shows which player, speed and jump height it worked with. They come from the
player's collider and `character`, and from script properties named `speed` and `jump`
in the scene file. Give the right numbers if they are wrong.

The check does not know what scripts open or move. Tell it in the scene:

```json
{"name": "Gate", "levelHint": {"opens": true}},
{"name": "Barge", "rigidBody": {"kinematic": true}, "levelHint": {"travel": [0, 0, -8.9]}}
```

`opens` leaves the colliders of a gate out. `travel` is how far a lift or ferry moves from its place and back, relative to its parent. Ground beside its whole way can then be reached with it. `assumed` lists both. The game ignores the hint, so let a playtest prove that the gate really opens.

Things moved by a script or a body may float and overlap. Put parts that belong
together below one parent, then they count as one thing. `skipped` says what could not
be checked: levels with portals, or without colliders, have no known reachable places.

Fix a finding, then ask again. For a jump that has to work, write a playtest as well.
