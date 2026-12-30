Named actions for keyboard, mouse and gamepad.

Actions are listed in `project.json`. Always offer a gamepad binding as well.

```json
"input": {
  "move_x": {"positive": ["D", "Right", "PadRight", "LeftStickRight"],
             "negative": ["A", "Left", "PadLeft", "LeftStickLeft"]},
  "jump": ["Space", "PadA"]
}
```

```cpp
body()->velocity.x = input().axis("move_x") * speed;   // -1 to 1
if (input().pressed("jump")) jump();                    // once per press
if (input().held("fire")) charge(dt);                   // also released("fire")
```

- Without `input` in `project.json` there are `move_x`, `move_y`, `jump` and `fire`.
- Read presses that move bodies in `onFixedUpdate`. No press is lost or seen twice there.
- Bindings are `A` to `Z`, `0` to `9`, `Space`, `Enter`, `Tab`, `Escape`, `Left`, `Right`, `Up`, `Down`, `LeftShift`, `MouseLeft`, `MouseRight`, `PadA`, `PadB`, `PadX`, `PadY`, `PadUp`, `LeftStickUp` and so on. `vke check` corrects a wrong name.
- Escape closes a packaged game unless an action uses it.

## Mouse look

Call `setCursorCaptured(true)` in `onStart` to hide the cursor and allow unlimited motion. Use `setCursorCaptured(false)` for menus. `mousePosition()` gives window pixels from the top left. Positive X goes right and positive Y goes down.

```cpp
void onUpdate(float) override {
    const auto motion = mouseDelta();
    transform().rotation.y -= motion.x * 0.12f; // degrees per pixel
}
```

`mouseDelta()` gives the movement since the last frame. Do not multiply by `dt`. In `onFixedUpdate` the movement accumulates until a physics step runs and is applied once. Choose one hook for turning. The first device sample after changing capture sets a new baseline so the camera stays steady.

Use `moveMouse(100, -50)` in a playtest to move right and up. See the First Person template and `vke docs playtests`.
