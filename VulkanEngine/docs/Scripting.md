# VKE Scripting Guide

VKE scripts are hot-reloaded C++ classes that attach to entities in a VKE editor
project. They are meant for gameplay behavior: moving entities, reading input,
finding other entities, editing exposed values in the Inspector, and reacting
while Play mode is running.

The scripting layer is deliberately small. There is no Lua, Python, visual
scripting, or separate CMake target for scripts. Put `.cpp` files in your
project's `scripts/` folder and attach the registered classes to entities. The
editor compiles them whenever you save.

## Quick Start

Build the engine and launch the editor:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc)
./build/vke-editor
```

Create a project from the Welcome window, or open one directly:

```bash
./build/vke-editor projects/First_game
```

A VKE editor project looks like this:

```text
my_project/
  project.json
  scenes/
    main.scene
  scripts/
    Rotator.cpp
  assets/
  .vke/
```

The editor compiles every `scripts/**/*.cpp` file into `.vke/scripts.so`. Build
errors appear in the Console panel. Click one to open the file at that line.

## Your First Script

Create `scripts/Rotator.cpp`:

```cpp
#include <vke/Script.hpp>

class Rotator : public vke::Script {
public:
    float speed = 90.0f; // degrees per second

    void onUpdate(float dt) override {
        transform().rotation.y += speed * dt;
    }

    VKE_SCRIPT(Rotator, VKE_PROPERTY(speed))
};
```

In the editor:

1. Open your project.
2. Select an entity.
3. Click `Add Component`.
4. Open `Script`.
5. Choose `Rotator`.
6. Edit `speed` in the Inspector.
7. Press `Play`.

Change the `.cpp` file and save it. The editor rebuilds it in the background and
swaps in the new version. While a build fails, the last working version stays
available. **Play** waits for a build that is still running.

## Script Anatomy

Every script is a default-constructible C++ class that derives from
`vke::Script`.

```cpp
#include <vke/Script.hpp>

class MyScript : public vke::Script {
public:
    void onStart() override {
        // Called once when the game enters Play mode.
    }

    void onFixedUpdate(float dt) override {
        // Called exactly 60 times per second of game time. Move bodies here.
    }

    void onUpdate(float dt) override {
        // Called once for every drawn frame. Use it for everything visual.
    }

    void onCollisionEnter(const vke::Collision& hit) override {
        // Touched hit.other. hit.normal points towards this entity.
    }
    void onCollisionExit(vke::Entity& other) override {}
    void onTriggerEnter(vke::Entity& other) override {}
    void onTriggerExit(vke::Entity& other) override {}

    void onTeleport(vke::Entity& entry, vke::Entity& exit) override {
        // This entity's body went through a portal.
    }

    void onDestroy() override {
        // Called when a started script's entity is destroyed or Play stops.
    }

    VKE_SCRIPT(MyScript)
};
```

Place `VKE_SCRIPT(ClassName, ...)` last in the class body. The class name passed
to `VKE_SCRIPT` is the name shown in the editor and stored in scene files.

## Lifecycle

| Moment | What happens |
| --- | --- |
| Open project | The editor compiles `scripts/**/*.cpp`, loads `.vke/scripts.so`, and creates script instances for existing script slots. |
| Edit mode | Script instances exist so the Inspector can edit their properties, but no hook runs. |
| Play | `onStart` runs once. Each frame then runs as many `onFixedUpdate` and physics steps as time allows, collision callbacks after each, and one `onUpdate`. |
| Pause in the editor | Nothing runs. **F7** runs one fixed step and one `onUpdate`. |
| `setPaused(true)` | The game's own pause. Only `onUpdate` of scripts that return true from `realTime()` goes on. See [pause](topics/pause.md). |
| Entity switched off | No hook runs, except the exits of what it was touching. `onStart` waits until it is on for the first time. |
| Stop | The exact pre-play scene snapshot is restored. Runtime changes made by scripts are discarded. |
| Save a script | The editor recompiles changed files in the background, then captures property values, swaps the library, recreates instances and reapplies matching properties. |

Reloading preserves properties by name and type. If you rename a property or
change its type, existing saved values for that member are skipped and the C++
default is used.

## Inspector Properties

Expose editable and serialized members with `VKE_PROPERTY`.

Supported property types:

| C++ type | Inspector widget |
| --- | --- |
| `float` | drag float |
| `int` | drag int |
| `bool` | checkbox |
| `glm::vec3` | three float fields |
| `std::string` | text field |
| `vke::EntityRef` | entity list, or drop an entity from the Hierarchy |

An `EntityRef` keeps pointing to the same entity across saving, duplicating and
prefabs, unlike a name. `ref.get(scene())` returns the entity or null.

Example with all supported types:

```cpp
#include <vke/Script.hpp>

class InspectorDemo : public vke::Script {
public:
    float speed = 3.0f;
    int mode = 0;
    bool enabled = true;
    glm::vec3 offset{0.0f, 1.0f, 0.0f};
    std::string targetName = "Sun";

    void onUpdate(float dt) override {
        if (!enabled) return;

        if (vke::Entity* target = scene().findByName(targetName)) {
            target->transform().rotation.y += speed * dt;
            target->transform().position = transform().position + offset;
        }
    }

    VKE_SCRIPT(InspectorDemo,
        VKE_PROPERTY(speed),
        VKE_PROPERTY(mode),
        VKE_PROPERTY(enabled),
        VKE_PROPERTY(offset),
        VKE_PROPERTY(targetName))
};
```

Scene JSON stores script slots like this:

```json
{
  "scripts": [
    { "type": "Rotator", "props": { "speed": 90.0 } }
  ]
}
```

Normally you do not need to edit this by hand. Use the Inspector and `Ctrl+S`.

## Useful API

These helpers are available inside every `vke::Script`:

| Helper | Use |
| --- | --- |
| `entity()` | The entity this script is attached to. |
| `transform()` | Shortcut for `entity().transform()`. |
| `scene()` | Access to all scene entities. |
| `app()` | Access to the running `vke::Application`. |
| `window()` | Access to the engine window. |
| `renderer()` | Access to the renderer facade. |
| `input()` | Named actions: `axis("move_x")`, `held`, `pressed` and `released("jump")`. |
| `body()` | The `RigidBodyComponent` that moves this entity, or null. |
| `physics()` | Gravity and the simulation. |
| `audio()` | `audio().play("assets/hit.wav", volume, pitch)` plays a sound once. |
| `audio().playAt(clip, position)` | Play once at a fixed world position. Optional volume, pitch and range default to 1, 1 and 20 world units. See [audio](topics/audio.md). |
| `spawn(prefab, position)` | Adds an instance of a prefab. Returns null if it cannot be read. |
| `setPaused(on)`, `setTimeScale(scale)` | Stop the game or change its speed. See [pause](topics/pause.md). |
| `mine()`, `request(entity, text)` | Multiplayer: who decides, and asking them. See [topics/multiplayer.md](topics/multiplayer.md). |
| `drawText(text, at, size, color)` | Shows text for one frame. `at` runs from `{0, 0}` (top left) to `{1, 1}`. |
| `worldToScreen(position)` | Projects a world point to window pixels from the top left. Returns an empty optional outside the camera view or without a camera. For a label that tracks an entity, set [`ui.follow`](topics/ui.md#labels-that-follow-a-player). |
| `keyDown(code)` | True while a key is held. Include `<vke/Keys.hpp>` for key names. |
| `mouseButtonDown(code)` | True while a mouse button is held. Include `<vke/Keys.hpp>` for mouse names. |
| `mousePosition()`, `mouseDelta()` | Cursor position and relative movement in window pixels. Positive X goes right and positive Y goes down. Use `moveMouse(dx, dy)` in [playtests](topics/playtests.md). |

Entity helpers:

```cpp
auto* light = entity().get<vke::LightComponent>();
if (!entity().has<vke::CameraComponent>()) {
    entity().add<vke::CameraComponent>();
}
entity().remove<vke::LightComponent>();
entity().setActive(false); // out of the game, with everything below it
```

Transform values use degrees for rotation:

```cpp
transform().position = {0.0f, 2.0f, 6.0f};
transform().rotation = {-12.0f, 0.0f, 0.0f};
transform().scale = {1.0f, 1.0f, 1.0f};

glm::vec3 forward = transform().forward();
glm::vec3 right = transform().right();
glm::vec3 up = transform().up();
```

Transforms are relative to the entity's parent. Use `entity().worldPosition()`
and `entity().setWorldPosition(p)` for entities that have one.

## Input, Physics and Sound

Set up actions under **Edit → Project settings**. New projects have `move_x`,
`move_y`, `jump` and `fire` for keyboard, mouse and gamepad.

Add a **Collider** to everything solid and a **Rigid Body** to what moves. This
is the player of the Pickup Game template, slightly shortened:

```cpp
#include <vke/Script.hpp>

class Player : public vke::Script {
public:
    float speed = 5.0f;
    float jump = 9.5f;

    void onFixedUpdate(float) override {
        auto* body = this->body();
        if (!body) return;
        body->velocity.x = input().axis("move_x") * speed;
        if (body->grounded && input().pressed("jump")) {
            body->velocity.y = jump;
            audio().play("assets/jump.wav");
        }
    }

    void onTriggerEnter(vke::Entity& other) override {
        if (other.name == "Coin") scene().destroyEntity(other.id());
    }

    VKE_SCRIPT(Player, VKE_PROPERTY(speed), VKE_PROPERTY(jump))
};
```

- Set velocities in `onFixedUpdate`, so that the game plays the same at every
  frame rate. Writing a body's position teleports it.
- Check **Trigger** on a collider to be told about overlap instead of blocking.
- Set collision `layer` and `mask` on each collider. Both must accept the other's layer. See [physics](topics/physics.md#collision-layers-and-rays) for ray filters.
- A **Kinematic** body moves only by its velocity and carries what stands on it.
- Bodies do not rotate by themselves. Turn them with `transform().rotation`.
- One of the two entities needs a Rigid Body for any callback to happen.
- Colliders on children belong to the parent's body, and its scripts are called
  too. The exit callbacks are not called when the other entity was destroyed.

### Turning a bone

Call `rig->setBoneRotation("Head", {0, 25, 0})` on a `SkinnedMeshRendererComponent` to turn a head while the character walks. The local offset applies after blending. Set it to `{}` to resume the original pose. See [animation](topics/animation.md#turning-a-bone).

### Portals

**Add Component → Portal** makes an entity a portal in a 3D scene. Choose the
other one under **Leads to**. It faces along its blue axis; place it about 0.01
in front of a wall. The wall needs no hole. Rigid bodies pass through and keep
their speed. A portal is closed while its **Open** value is 0.

- `Physics::raycast(scene(), origin, direction, distance, &entity())` finds the
  first solid collider on a line, for example where a portal gun points.
- `portalPassage(entry, exit)` is the matrix that takes positions and directions
  from one side to the other. `portalBetween(scene(), a, b)` returns the portal
  a line goes into.
- Check **Upright** on a player's Rigid Body and turn the view in `onTeleport`.
  Put the entity's position at the eye, with the collider below it, so that the
  view changes sides at the right moment.
- **Visible** on a Mesh Renderer shows a mesh only in the main view (a gun) or
  only through portals (the player's own body).

The Portal Gun template has complete `Player` and `PortalGun` scripts.

## Example: Keyboard Movement

```cpp
#include <vke/Script.hpp>
#include <vke/Keys.hpp>

#include <glm/geometric.hpp>

class KeyboardMover : public vke::Script {
public:
    float speed = 5.0f;
    float turnSpeed = 120.0f;

    void onUpdate(float dt) override {
        auto& t = transform();

        if (keyDown(vke::Key::A)) t.rotation.y += turnSpeed * dt;
        if (keyDown(vke::Key::D)) t.rotation.y -= turnSpeed * dt;

        glm::vec3 move{0.0f};
        if (keyDown(vke::Key::W)) move += t.forward();
        if (keyDown(vke::Key::S)) move -= t.forward();

        if (glm::length(move) > 0.001f) {
            t.position += glm::normalize(move) * speed * dt;
        }
    }

    VKE_SCRIPT(KeyboardMover,
        VKE_PROPERTY(speed),
        VKE_PROPERTY(turnSpeed))
};
```

Key names live in `vke::Key`, and mouse buttons live in `vke::Mouse`.

```cpp
if (keyDown(vke::Key::Space)) {
    transform().position.y += 4.0f * dt;
}

if (mouseButtonDown(vke::Mouse::Left)) {
    // Fire, select, interact, etc.
}
```

## Example: Pulsing Light

Attach this to an entity with a `LightComponent`.

```cpp
#include <vke/Script.hpp>

#include <algorithm>
#include <cmath>

class LightPulse : public vke::Script {
public:
    float minIntensity = 0.25f;
    float maxIntensity = 3.0f;
    float speed = 2.0f;
    float time = 0.0f;

    void onUpdate(float dt) override {
        auto* light = entity().get<vke::LightComponent>();
        if (!light) return;

        time += dt;
        const float wave = 0.5f + 0.5f * std::sin(time * speed);
        light->intensity = std::lerp(minIntensity, maxIntensity, wave);
    }

    VKE_SCRIPT(LightPulse,
        VKE_PROPERTY(minIntensity),
        VKE_PROPERTY(maxIntensity),
        VKE_PROPERTY(speed))
};
```

The `time` member is not listed in `VKE_PROPERTY`, so it is not shown in the
Inspector and is not serialized.

## Example: Follow Another Entity

```cpp
#include <vke/Script.hpp>

class FollowTarget : public vke::Script {
public:
    std::string targetName = "Player";
    glm::vec3 offset{0.0f, 3.0f, 7.0f};
    float followSpeed = 8.0f;

    void onUpdate(float dt) override {
        vke::Entity* target = scene().findByName(targetName);
        if (!target) return;

        glm::vec3 desired = target->transform().position + offset;
        transform().position += (desired - transform().position) * followSpeed * dt;
    }

    VKE_SCRIPT(FollowTarget,
        VKE_PROPERTY(targetName),
        VKE_PROPERTY(offset),
        VKE_PROPERTY(followSpeed))
};
```

Entity names are not required to be unique. `findByName` returns the first match.

## Reading another script

Put a script class in a shared header such as `scripts/Ball.hpp` and include it
in at least one script `.cpp`. With that definition in scope, use
`entity.script<Ball>()` to get the first live instance of that class or null.
A playtest can include the same header from `../scripts/Ball.hpp`.

```cpp
if (auto* ball = spawn("prefabs/Ball.prefab", transform().position)) {
    if (auto* script = ball->script<Ball>()) script->range = 4.f;
}
```

The prefab’s saved properties are available at lookup. The next hook dispatch
runs `onStart` with your changes. Store an `EntityRef` and look the script up
again each frame. Destroying the entity or reloading scripts invalidates pointers.

## Editor Workflow

| Action | Where |
| --- | --- |
| Compile and load scripts | Opening a project does this automatically. |
| Reload scripts | Happens when you save a file. The icon beside **Play** or `Ctrl+R` checks again. |
| Choose the program that opens errors | Set `VKE_SCRIPT_EDITOR`, for example to `code -g {file}:{line}`. |
| Attach script | Select entity -> `Add Component` -> `Script` -> choose class. |
| Edit properties | Select entity, then edit the script panel in the Inspector. |
| Save scene | `File` -> `Save Scene`, or `Ctrl+S`. |
| Run scripts | Press `Play`. |
| Pause, or advance one step | `F6`, `F7`. |
| Stop play mode | Press `Stop` or `Esc`. |
| Package the game | **File → Package game**. |
| See compiler errors | Select **Console** in the bottom panel or **View → Console**. |

You can validate scripts without opening a Vulkan window:

```bash
./build/vke-editor --compile-test path/to/project
```

Successful output lists every registered class and property:

```text
Rotator: speed(float)
KeyboardMover: speed(float) turnSpeed(float)
```

## Rules and Gotchas

- Include `<vke/Script.hpp>` in every script `.cpp`.
- Include `<vke/Keys.hpp>` when using `vke::Key::*` or `vke::Mouse::*`.
- Put script source files under the project's `scripts/` folder.
- Any number of script classes can live in one `.cpp`, but one class per file is easier to maintain.
- A script class must be default-constructible because the engine creates it with `new ClassName()`.
- Put `VKE_SCRIPT(...)` last in the class body.
- Only list simple member variables in `VKE_PROPERTY(...)`.
- Multiple scripts can be attached to the same entity.
- Scripts run only in Play mode. Inspector editing works in Edit mode because instances still exist.
- An exception from a hook stops that script until the next Play. The Console names the script, the hook and the entity.
- Stop restores the pre-play snapshot, so runtime script changes are not kept.
- `.vke/` contains generated script libraries and should stay out of version control.

## Troubleshooting

| Problem | Check |
| --- | --- |
| Script class is not in the Add Component menu | Open the Console. The project may not have compiled, or the class may be missing `VKE_SCRIPT`. |
| `the library has no VKE_SCRIPT classes` | At least one compiled script class must include `VKE_SCRIPT(ClassName, ...)`. |
| Inspector says `Class missing from script library` | The scene references a script type that is no longer registered. Restore the class or remove the script slot. |
| Property value reset after reload | The property name or type changed. Matching is by property name and exact supported type. |
| Key names do not compile | Add `#include <vke/Keys.hpp>`. |
| Changes vanish after Stop | This is expected. Play mode restores the scene snapshot. Make persistent edits in Edit mode and save. |
| No `.cpp` files found | Add at least one `.cpp` file under `scripts/`. |
