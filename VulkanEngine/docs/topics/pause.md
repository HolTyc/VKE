Pausing, slow motion and switching entities off, with a complete pause menu.

## Pause and speed

```cpp
setPaused(true);       // from the next frame on. Ask with paused()
setTimeScale(0.5f);    // half as fast, from 0.01 to 10. Ask with timeScale()
```

In a pause no script, physics step, animation, particle or sound goes on. These do:

- Buttons, with mouse, keyboard and gamepad.
- Scripts that return true from `realTime()`. Their `onUpdate` gets real seconds, in slow motion too.
- Persistent music, and sounds that start during the pause.
- `loadScene()`. A new scene always starts running, at normal speed.

Unlike in Unity, `onUpdate` of other scripts does not run at all, so nobody turns or shoots behind a menu. `setTimeScale(0)` is refused with a warning. Presses made in a pause are forgotten when it ends, so the button that closes the menu is not also a jump.

Slow motion makes fixed steps rarer, not shorter, so jumps reach the same height. Sounds keep their pitch.

In multiplayer a pause stops only this computer, and on the host everything the host owns. Show the menu without a pause there.

## Switching entities off

```cpp
if (auto* door = scene().findByName("Door")) door->setActive(false);
```

`"active": false` beside the `name` does the same from the start. The entity and everything below it is then not drawn, lit, heard or touched, and its scripts wait.

- `active()` tells whether an entity takes part. `activeSelf()` is its own setting, which it keeps while a parent is off.
- `findByName`, `findByUuid` and `EntityRef` still find it. `forEach` visits what is on, `forAll` everything.
- `onStart` runs when the entity is on for the first time. There is no hook for switching.
- What it touched gets `onTriggerExit` or `onCollisionExit`, and so does the entity itself.
- Velocities and script values stay. Sounds with `playOnStart` start again.
- A script cannot switch its own entity on again, because it waits as well. Put it on another one, such as the parent.
- In multiplayer the setting of the owner follows for everyone.

## A pause menu

The script is on an entity that stays on. Everything to see is below another one, which starts switched off.

```json
{"id": "000000000000a021", "name": "Pause",
 "scripts": [{"type": "PauseMenu", "props": {"menu": {"entity": "000000000000a022"}}}]},
{"id": "000000000000a022", "name": "Pause Menu", "active": false},
{"id": "000000000000a025", "name": "Resume", "parent": "000000000000a022",
 "ui": {"kind": "button", "text": "Resume", "anchor": [0.5, 0.5], "size": [280, 60]}}
```

```cpp
#include <vke/Script.hpp>

class PauseMenu : public vke::Script {
public:
    vke::EntityRef menu;
    bool realTime() const override { return true; }
    void onUpdate(float) override {
        auto* resume = scene().findByName("Resume")->get<vke::UIComponent>();
        if (!input().pressed("pause") && !resume->clicked) return;
        const bool open = !paused();
        setPaused(open);
        setCursorCaptured(!open);
        if (auto* e = menu.get(scene())) e->setActive(open);
        if (open) resume->focus();
    }
    VKE_SCRIPT(PauseMenu, VKE_PROPERTY(menu))
};
```

The First Person template has this menu with a Quit button and a playtest. Give the action `pause` a key other than Escape too, because Escape stops Play in the editor.
