# VKE — Vulkan engine and editor for 2D and 3D

VKE is a C++20 game engine for Linux built on Vulkan, GLFW, GLM and Dear ImGui.
Everything lives in one [`VulkanEngine/`](VulkanEngine/) folder: the engine
library, a single editor for 2D and 3D projects, hot-reloaded C++ scripting,
peer-to-peer multiplayer and several sample games.

![The VKE editor with a 3D project open](VulkanEngine/docs/images/editor-3d.png)

[Launcher](VulkanEngine/docs/images/launcher.png) · [2D workspace](VulkanEngine/docs/images/editor-2d.png) · [3D workspace](VulkanEngine/docs/images/editor-3d.png) · [Scripting guide](VulkanEngine/docs/Scripting.md) · [Editor plan](VulkanEngine/docs/EditorPlan.md)

## Features

### One editor for 2D and 3D

- **Launcher.** Start a 2D or 3D project from a template (Empty, Basic 2D,
  Basic 3D, First Person or Multiplayer), open an existing one, or reopen one
  of the last four projects.
- **Scene viewport.** Click a sprite or mesh to select it. Drag axis arrows or
  the center ring to move it, with optional half-unit snapping. Frame the
  selection, toggle the grid and see the world axes.
- **Hierarchy and Inspector.** Search entities, create, rename, duplicate and
  delete them, and edit components with draggable fields.
- **Undo and redo.** Scene edits keep up to 64 steps. The status bar marks
  unsaved changes, and the editor asks before discarding them.
- **Project panel.** Browse the project's files in a folder tree and icon grid.
  Create scripts, scenes and folders, rename and delete files, and add models
  or images to the scene from the context menu.
- **Play mode.** Play runs scripts against a snapshot of the scene. Stop
  restores the scene exactly as it was.

### 2D

- Sprites as colored quads or PNG/JPEG textures, with tint and draw layers.
- A batched sprite renderer, shared by the editor and the standalone 2D sample.
- An orthographic editor camera that pans and zooms.

### 3D rendering

- Forward Blinn-Phong shading with directional, point and spot lights (up to 8).
- Built-in cube, sphere and plane, Wavefront OBJ models and binary glTF (`.glb`).
- Textures loaded with stb_image (sRGB and mipmapped).
- GPU-skinned glTF characters with animation clip playback.
- Custom GLSL shaders per material. Toon, matcap, rim, normal and checker
  examples are included.
- An optional fullscreen post-process pass, such as the VHS filter in the
  Backrooms.
- Continuous rendering for games, or on-demand rendering for tools.

### C++ scripting

- Scripts are plain C++ files in a project's `scripts/` folder.
- The editor compiles them with g++ and loads them without restarting.
  **Ctrl+R** reloads them and keeps the values you set in the Inspector.
- `VKE_PROPERTY` exposes float, int, bool, vec3 and string members in the
  Inspector and saves them with the scene.
- Scripts can read the keyboard and mouse, find and spawn entities, and use
  the network.

### Peer-to-peer multiplayer

- One player hosts and up to seven others join with a 6-digit PIN.
- Hosts are found automatically on the same network. Over the internet, a small
  rendezvous server (`vke-rendezvous`) introduces the players, and game traffic
  still goes directly between them. You can also join a forwarded `ip:port`.
- Adding `vke::NetworkComponent` to an entity spawns it and keeps it in sync on
  every peer.

### Sample games

| Target | What it is |
| --- | --- |
| `sandbox` | A minimal scene that shows the basic engine API. |
| `backrooms` | An endless first-person walk through procedurally generated Backrooms, with flickering lights, a flashlight, a VHS filter and synthesized audio. |
| `shooter` | VKE Skirmish, a free-for-all first-person arena shooter for up to 8 players. |
| `coven` | A top-down 1v1 wizard duel, against the AI or online. |
| `netdemo` | Host or join by PIN and move one synced cube per player. |

`VulkanEngine/projects/First_game/` is an editor project you can open with
`vke-editor`.

## Build and launch on Linux

You need a Vulkan driver, CMake 3.21 or newer, and a C++20 compiler. On Debian
or Ubuntu, run `bash VulkanEngine/setup.sh` once to install the system
dependencies. The first CMake configure downloads Dear ImGui, tinyobjloader,
cgltf, nlohmann/json and miniaudio, so it needs network access.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
./build/vke-editor
```

`./run.sh` configures, builds and launches the editor in one step. Every game
binary is placed in `build/`, for example `./build/backrooms` or
`./build/shooter`.

## Choose a project

- **New 2D Project** opens the Basic 2D template. Right-drag to pan and scroll
  to zoom. Choose **Create → Sprite** to add a colored quad, or put a PNG or
  JPEG in the project's `assets/` folder and right-click it in the Project
  panel to choose **Add to Scene**. Edit position, rotation, scale, tint and
  layer in the Inspector. Higher layers draw on top. Press **Play** and move
  the player with WASD or the arrow keys.
- **New 3D Project** starts with Basic 3D selected. Empty, First Person and
  Multiplayer are also available. Hold the right mouse button and use WASD and
  Q/E to fly the editor camera.
- **Open Existing Project** reads the mode from `project.json`. The
  `dimension` field accepts `"2D"` or `"3D"` and defaults to 3D. You can also
  launch a project directly with `./build/vke-editor /path/to/project`.

The launcher stores recent project paths in `$XDG_CONFIG_HOME/vke/recent.txt`
(by default `~/.config/vke/recent.txt`). Only open projects you trust: the
editor compiles and runs their C++ scripts.

## Edit a scene

Click a sprite or mesh in the scene, or search for it in **Hierarchy**. Use
**+** beside the hierarchy title to create an entity. Drag a colored arrow to
move the selection along an axis, or drag the center ring to move it across
the view. In 2D you can drag sprites directly. Hold **Ctrl** or enable
**Snap** for half-unit steps.

In the **Inspector**, drag numeric fields or Ctrl-click them to type a value.
Rotation and scale are edited here. Right-click a component header to remove
the component. Drag the borders between panels to resize them. **View**
restores the default sizes and **Help** lists common interactions.

| Action | Shortcut |
| --- | --- |
| Frame the selection / reset the editor camera | F / Home |
| Toggle grid / bottom panel | G / Ctrl+J |
| Rename / duplicate / delete a scene entity | F2 / Ctrl+D / Delete |
| Undo / redo scene edits | Ctrl+Z / Ctrl+Shift+Z or Ctrl+Y |
| Save scene / open project | Ctrl+S / Ctrl+O |
| Reload C++ scripts | Ctrl+R |
| Play / stop and restore edits | F5 / Esc |

Undo history belongs to the current scene and keeps up to 64 steps within a
32 MiB budget. Changes to files in the Project panel happen on disk and can't
be undone from the editor. **File → New Project** lets you pick 2D or 3D again
without restarting.

## Write a game in C++

Besides editor projects, you can write a game directly against the engine API
and build it as its own executable:

```cpp
#include <vke/vke.hpp>

class MyGame : public vke::Application {
    using vke::Application::Application;

    void onStart() override {
        auto& cube = scene().createEntity("Cube");
        cube.add<vke::MeshRendererComponent>().mesh =
            renderer().primitive(vke::Primitive::Cube);
    }
    void onUpdate(float dt) override { /* game logic */ }
};

int main() {
    MyGame app(vke::AppConfig{.title = "My Game"});
    app.run();
}
```

Put the sources in `VulkanEngine/projects/<name>/src/`, add a `CMakeLists.txt`
containing `vke_add_project(<name>)`, and run the CMake configure again. The
[engine guide](VulkanEngine/README.md) covers the project layout, and
[`VulkanEngine/CLAUDE.md`](VulkanEngine/CLAUDE.md) is the full API reference.

## Repository layout

```
.
├── CMakeLists.txt          # root build: engine, editor, games and tests
├── run.sh                  # configure, build and launch the editor
├── tests/                  # editor core and template script tests
└── VulkanEngine/
    ├── engine/             # the vke library: public headers in include/vke/
    ├── editor/             # vke-editor and its project templates
    ├── assets/shaders/     # engine GLSL shaders, 2D sprite shaders included
    ├── projects/           # sample games, one folder each
    ├── samples/sprite2d/   # the original standalone 2D engine sample
    ├── tools/rendezvous/   # PIN introduction server for internet play
    ├── docs/               # scripting guide, editor plan, screenshots
    └── cmake/              # the vke_add_project() helper
```

The [standalone 2D sample](VulkanEngine/samples/sprite2d/README.md) keeps the
original 2D API with its own CMake build. It builds its sprite rendering from
the engine's `engine/src/render/` and `assets/shaders/`.

## Development

Configure a separate Debug build to turn on the Vulkan validation layers.
Validation messages are printed to stderr with a `[vulkan]` prefix.

```bash
cmake -S . -B build-debug -DCMAKE_BUILD_TYPE=Debug
cmake --build build-debug -j"$(nproc)"
```

The scene history, picking, grid and starter script tests run without a window:

```bash
cmake --build build --target vke-editor editor-core-tests
ctest --test-dir build --output-on-failure
```

## About this project

VKE is an experimental engine written by AI. Expect rough edges, missing
features and breaking changes, and don't rely on it for production work.
