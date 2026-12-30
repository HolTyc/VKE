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
- `setCursorCaptured(true)` hides the mouse for looking around, `mousePosition()` returns pixels, y counted downwards. While captured it goes on without limits: turn the view by the difference to the frame before, and take the first position in `onStart` after capturing. Playtests cannot move the mouse, so give looking around a gamepad axis as well.
- Escape closes a packaged game unless an action uses it.
