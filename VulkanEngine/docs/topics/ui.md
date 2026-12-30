Text, pictures, buttons and bars on top of the game.

```json
{"name": "Start", "ui": {"kind": "button", "text": "Start", "anchor": [0.5, 0.6],
  "offset": [0, 0], "size": [260, 64], "fontSize": 30,
  "color": [1, 1, 1, 1], "background": [0.12, 0.18, 0.26, 1], "order": 1}}
```

- `kind` is `text`, `image` (with `texture`), `button` or `bar` (with `value` from 0 to 1).
- Sizes and offsets are in pixels of a 1280×720 view and scale with the window.
- `anchor` [0, 0] is the top left, [1, 1] the bottom right. The same corner of the widget is attached there, so [1, 0] keeps it inside the top right corner.
- Buttons work with mouse, keyboard (arrows, Tab, Enter, Space) and gamepad. The lowest `order` has the focus first.

```cpp
void onUpdate(float) override {
    auto* button = entity().get<vke::UIComponent>();
    if (button && button->clicked) loadScene("scenes/level1.scene");
}
```

- Widgets with a lower `order` are drawn first and get the focus first. Give panels behind buttons a negative one.
- A widget is placed by `anchor` and `offset` only. A parent does not move it.
- Only buttons and bars draw their `background`. Put an `image` without a texture, or with one, behind a text.

Update text the same way: `scene().findByName("Score")->get<vke::UIComponent>()->text = "3 / 6";`. `visible` hides a widget and `enabled` false makes a button inactive.

Check the result with `vke shot`. Long texts can leave their box.
