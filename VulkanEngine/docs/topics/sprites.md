2D pictures, animation, tilemaps, camera and particles.

## Sprites

`"sprite": {"texture": "assets/hero.png", "color": [1, 1, 1, 1], "layer": 2}` draws a rectangle of 1×1 units, sized by `transform.scale`. Without a texture it is a plain colored rectangle. A negative `scale.x` mirrors it.

## Animation

A sheet is one picture with frames of equal size. Frame 0 is at the top left, counting goes right, then down.

```json
"sprite": {"texture": "assets/hero.png"},
"animation": {"columns": 8, "rows": 1, "clip": "idle", "clips": {
  "idle": {"first": 0, "count": 2, "fps": 3},
  "run":  {"first": 2, "count": 4, "fps": 12},
  "land": {"first": 6, "count": 2, "fps": 10, "loop": false}}}
```

```cpp
entity().get<vke::SpriteAnimationComponent>()->play("run");   // does not restart a running clip
```

## Tilemaps

A level drawn with characters. The entity's position is the center of the top left tile, columns go right and rows go down.

```json
"tilemap": {"tileSize": 1, "layer": -1,
  "rows": ["............",
           "....###.....",
           "############"],
  "legend": {"#": {"color": [0.3, 0.2, 0.5, 1], "solid": true}}}
```

All rows have the same length. `.` and space are empty. Solid tiles are colliders without seams, so no further collider is needed. A person can paint the same map in the Inspector.

A tile can show one frame of a sprite sheet, counted from 0 at the top left. `color` tints it.

```json
"legend": {
  "#": {"texture": "assets/tiles.png", "columns": 8, "rows": 4, "frame": 3, "solid": true},
  "~": {"texture": "assets/tiles.png", "columns": 8, "rows": 4, "frame": 12, "solid": true, "castShadows": false}}
```

In the Inspector, choose a **Picture** for the brush and click the frame. Use one sheet for all tiles of a map, which draws them together, and put frames with similar edges side by side, because small views blend neighbors a little.

## Camera

```json
"camera": {"orthoSize": 5}, "follow": {"target": {"entity": "000000000000a102"},
  "offset": [2, 0, 0], "min": [7, 0], "max": [40, 6], "speed": 8}
```

`min` and `max` limit the center of the view. With `orthoSize` 5 and a 16:9 window it shows 10 units in height and 17.8 in width.

## Particles

`"particles": {"rate": 20, "lifetime": 0.6, "size": 0.1, "spread": 1, "velocity": [0, 2, 0], "gravity": [0, -4, 0], "color": [1, 0.8, 0.3, 1], "layer": 3}`. Set `emitting` from a script for short bursts.

The Courier template uses all of this. For darkness, lamps and shadows see the topic lights.
