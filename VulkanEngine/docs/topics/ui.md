Text, pictures, buttons, panels and bars on top of the game.

```json
{"name": "Start", "ui": {"kind": "button", "text": "Start", "anchor": [0.5, 0.6],
  "offset": [0, 0], "size": [260, 64], "fontSize": 30,
  "color": [1, 1, 1, 1], "background": [0.12, 0.18, 0.26, 1], "order": 1}}
```

- `kind` is `text` (default), `image` (with `texture`), `button`, `panel` or `bar` (with `value` from 0 to 1).
- Sizes and offsets are in pixels of a 1280×720 view and scale with the window.
- `anchor` [0, 0] is the top left, [1, 1] the bottom right. The same corner of the widget is attached there, so [1, 0] keeps it inside the top right corner.
- Widgets with a lower `order` draw first. Use a negative order to put a panel behind other widgets.
- Parenting alone does not move a widget. Set `follow` to attach it to an entity.

## Labels that follow a player

Choose **Follow** in the Inspector or give the widget the player's scene ID. The example places the bottom center of the label 48 scaled pixels above the player's origin.

```json
{"name": "Name", "ui": {"text": "YOU", "follow": {"entity": "000000000000f201"},
  "anchor": [0.5, 1], "offset": [0, -48], "size": [86, 24], "fontSize": 18,
  "background": [0.02, 0.08, 0.12, 0.84]}}
```

In a script, set `label.follow = player.uuid();` on a `UIComponent`. Set it to zero to return to a fixed screen anchor. A widget can follow its own entity, as in the Firefly Pond frog prefab. The camera projects the target every frame. The widget stays upright and keeps its UI size. A missing target or a target outside the camera view hides the widget and removes it from button navigation. Walls do not obscure UI.

For a point in the world, `worldToScreen(position)` returns an optional position in window pixels from the top left, in the same units as `mousePosition()`. It is empty without a camera or outside the view. In 2D only X and Y matter. This example tests a 24-pixel radius around the entity.

```cpp
const auto at = worldToScreen(entity().worldPosition());
const bool nearby = at && glm::distance(mousePosition(), *at) < 24.f;
```

## Button focus

The first visible, enabled button in `order` gets focus. If a button with a lower order becomes available, it takes focus until the player navigates or clicks, or a script selects a button. Arrows, Tab and gamepad directions move focus. Enter, Space and PadA activate the focused button.

Call `focus()` once when a menu opens or a choice becomes available. The next input update selects that button before handling input. Hidden and disabled buttons discard requests. If several buttons request focus together, the first in order wins.

```cpp
void onStart() override {
    if (auto* button = entity().get<vke::UIComponent>()) button->focus();
}

void onUpdate(float) override {
    auto* button = entity().get<vke::UIComponent>();
    if (button && button->clicked) loadScene("scenes/level1.scene");
}
```

## Labels and panels

Text draws its `background` over the widget box. The default is transparent for text and dark for buttons, bars and panels. A `panel` draws only its background and never takes focus. Adjust `background.a` in a script to fade it.

```json
{"name": "Subtitle", "ui": {"text": "The gate is open", "anchor": [0.5, 0.9],
  "size": [480, 60], "fontSize": 32, "background": [0.02, 0.04, 0.08, 0.8],
  "outline": [0, 0, 0, 1], "outlineWidth": 1.5,
  "shadow": [0, 0, 0, 0.6], "shadowOffset": [2, 3]}}
```

Text and button labels accept `outline` and `shadow` as RGBA colors. Their alpha defaults to zero. Outline width and shadow offset use the same scaled pixels as the widget. Positive offsets move the shadow right and down.

Update text the same way: `scene().findByName("Score")->get<vke::UIComponent>()->text = "3 / 6";`. `visible` hides a widget and `enabled` false makes a button inactive. To show and hide a whole menu, put its widgets below one entity and use `setActive()`. The topic pause has a complete pause menu.

Check the result with `vke shot`. Long texts can leave their box.
