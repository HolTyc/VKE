# VKE — Vulkan engine and editor for 2D and 3D

VKE is a C++20 game engine for Linux in which an AI agent does most of the work
on a game, and you direct it, adjust things and take over in the editor whenever
you like. It also works without any agent.

Projects are plain text files. The agent changes them, checks them, plays the
game without a window and looks at the pictures. You see its changes live in the
editor and can undo a whole task with one click.

![The VKE editor with a 3D project open](VulkanEngine/docs/images/editor-3d.png)

[Launcher](VulkanEngine/docs/images/launcher.png) · [2D workspace](VulkanEngine/docs/images/editor-2d.png) · [3D workspace](VulkanEngine/docs/images/editor-3d.png) · [Scripting guide](VulkanEngine/docs/Scripting.md) · [Editor plan](VulkanEngine/docs/EditorPlan.md)

## Make a game with an AI agent

1. Build VKE and start the editor with `./run.sh` (see [below](#build-and-launch-on-linux)).
2. Create a project from a template and keep the editor open.
3. Start your agent, for example Claude Code or Codex, in the project folder. It
   reads the `AGENTS.md` there, which explains the `vke` tool.
4. Say what you want: "Add a second level with moving platforms."
5. Watch the result, press **Play** and tell it what feels wrong. Under
   **Activity** you can undo a task, pin a note to an entity ("this jump is too
   high") or lock one. "Make this bigger" works too, because the agent sees what
   you selected.

If you and the agent change the same scene, both changes are kept. Where you
both changed the same value, yours stays and the editor shows the conflict.

| `./build/vke` | What it does |
| --- | --- |
| `new`, `check`, `build`, `package` | Creates a project, finds every mistake in it, compiles and packages it |
| `scene`, `schema`, `docs` | Reads and changes scenes, lists all fields, explains one topic at a time |
| `play`, `test`, `shot` | Plays with simulated input, runs playtests and takes pictures, all without a window |
| `task`, `status`, `note`, `lock` | Groups changes for undo, shows your selection, notes and locks |
| `mcp` | Offers all of this to agents without a shell, e.g. `claude mcp add vke -- /path/to/VKE/build/vke mcp` |

Run `./build/vke new my-game --2d` for a blank 2D project with a camera.

Agents can write C++ that runs on your computer with your rights, so use the
agent's own sandbox and permission settings.

## Features

### One editor for 2D and 3D

- **Launcher.** Start a 2D or 3D project from a template (Empty, Empty 2D, Basic 2D,
  Pickup Game, Courier, Firefly Pond, Basic 3D, First Person, Multiplayer or Portal Gun), open an existing one, or
  reopen one of the last four projects.
- **Scene viewport.** Select one or several objects and move, rotate or scale
  them with handles, along world or local axes and with configurable snapping.
- **Hierarchy and Inspector.** Drop entities on each other to group them, search,
  copy, duplicate and delete them, and edit components with draggable fields.
- **Prefabs.** Save an entity and its children as a file and place it many
  times. Instances follow the file and keep their own changes, which you can
  revert or apply one by one.
- **Crash recovery.** Saves never leave a half-written file. Unsaved work is
  mirrored to disk, and the editor offers it after a crash.
- **Undo and redo.** Scene edits keep up to 64 steps. The status bar marks
  unsaved changes, and the editor asks before discarding them.
- **Project panel.** Browse the project's files in a folder tree and icon grid.
  Images show previews. Drag models, images, sounds and prefabs into the scene
  or onto Inspector fields. Scenes keep working when you rename or move files,
  and missing files are reported.
- **Play mode.** Play runs the game against a snapshot of the scene, with pause
  and single steps. Stop restores the scene exactly as it was.
- **Packaging.** Turn a project into a folder and a `.tar.gz` that run on other
  Linux computers without the editor.

### 2D

- Sprites as colored quads or PNG/JPEG textures, with tint and draw layers.
- Tilemaps that a person paints and an agent writes as text, with pictures from
  sprite sheets.
- Point, spot and ambient lights, with shadows from tiles, sprites and colliders
  that follow every movement.
- A batched sprite renderer, shared by the editor and the standalone 2D sample.
- An orthographic editor camera that pans and zooms.

### 3D rendering

- Forward Blinn-Phong shading with any number of directional, point and spot
  lights, soft shadows from the sun and spot lights, and 4x anti-aliasing.
- Built-in cube, sphere and plane, Wavefront OBJ models and binary glTF (`.glb`).
- Textures loaded with stb_image (sRGB and mipmapped).
- Base color and normal textures from `.glb` files, with several materials per
  model. Transparent materials and particles.
- GPU-skinned glTF characters with blending between clips and a table of states
  such as idle, run and jump. They can hold things in their hands.
- Objects out of view are skipped, and copies of a mesh are drawn together.
- Custom GLSL shaders per material. Toon, matcap, rim, normal and checker
  examples are included.
- An optional fullscreen post-process pass, such as the VHS filter in the
  Backrooms.
- Continuous rendering for games, or on-demand rendering for tools.

### C++ scripting

- Scripts are plain C++ files in a project's `scripts/` folder.
- The editor compiles changed files in the background when you save them and
  keeps the values you set in the Inspector. Click an error to open its line.
- `VKE_PROPERTY` exposes float, int, bool, vec3, string and entity members in
  the Inspector and saves them with the scene.

### Gameplay

- Named input actions for keyboard, mouse and gamepad, set per project.
- Rigid bodies, box, sphere, capsule and level-mesh colliders, triggers and
  collision callbacks in 2D and 3D, simulated 60 times per second whatever the
  frame rate. Bodies do not
  tumble: rotation is up to scripts.
- Characters that climb stairs, stand on slopes and ride platforms, and agents
  that find their own way through a level.
- Several scenes, menus and buttons for mouse, keyboard and gamepad, animated
  sprites, particles and a camera that follows.
- Pause, slow motion, and a switch for entities with everything below them.
- Portals you can see and move through, in the style of the game Portal. They
  keep momentum, work inside each other and show objects that are halfway
  through on both sides. The Portal Gun template has two test chambers.
- Audio sources and one-off sounds from `.wav`, `.mp3` and `.flac` files. Music
  goes on from scene to scene.

### Peer-to-peer multiplayer

- One player hosts and up to seven others join with a 6-digit PIN.
- Hosts are found automatically on the same network. Over the internet, a small
  rendezvous server (`vke-rendezvous`) introduces the players, and game traffic
  still goes directly between them. You can also join a forwarded `ip:port`.
- A networked prefab appears for every player, and script values marked with
  `VKE_SYNC` follow. Playtests run several players at once, with simulated delay
  and loss.

### Sample games

| Target | What it is |
| --- | --- |
| `sandbox` | A minimal scene that shows the basic engine API. |
| `backrooms` | An endless first-person walk through procedurally generated Backrooms, with flickering lights, a flashlight, a VHS filter and synthesized audio. |
| `shooter` | VKE Skirmish, a free-for-all first-person arena shooter for up to 8 players. |
| `coven` | A top-down 1v1 wizard duel, against the AI or online. |
| `netdemo` | Host or join by PIN and move one synced cube per player. |

Editor projects to open with `vke-editor`: `VulkanEngine/projects/moebius/`, a
3D puzzle with portals, and three small games that AI agents made from one-page
descriptions: `lantern/` (2D), `snowfort/` (2 to 4 players) and `crypt/` (first
person, 3D).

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
**+** beside the hierarchy title to create an entity. Shift-click to select
several. Drag a colored handle to move, rotate or scale along one axis, or the
center for all of them. In 2D you can drag sprites directly. Hold **Ctrl** or
enable **Snap** for fixed steps, and right-click **Snap** to choose them.

In the hierarchy, drop an entity on another to make it a child. It stays where
it is in the scene. Right-click it and choose **Create prefab** to reuse it. The
Inspector of an instance lists what differs from the prefab.

In the **Inspector**, drag numeric fields or Ctrl-click them to type a value.
Right-click a component header to remove
the component. Drag the borders between panels to resize them. **View**
restores the default sizes and **Help** lists common interactions.

| Action | Shortcut |
| --- | --- |
| Select / move / rotate / scale | Q / W / E / R |
| Switch between world and local handles | X |
| Cancel a drag | Esc |
| Add to the selection / select all | Shift-click / Ctrl+A |
| Copy / paste | Ctrl+C / Ctrl+V |
| Frame the selection / reset the editor camera | F / Home |
| Toggle grid / bottom panel | G / Ctrl+J |
| Rename / duplicate / delete a scene entity | F2 / Ctrl+D / Delete |
| Undo / redo scene edits | Ctrl+Z / Ctrl+Shift+Z or Ctrl+Y |
| Save scene / open project | Ctrl+S / Ctrl+O |
| Reload C++ scripts | Ctrl+R |
| Play / stop and restore edits | F5 / Esc |
| Pause / advance one step | F6 / F7 |
| Package the game | Ctrl+B |

Undo history belongs to the current scene and keeps up to 64 steps within a
32 MiB budget. Changes to files in the Project panel happen on disk and can't
be undone from the editor. **File → New Project** lets you pick 2D or 3D again
without restarting.

## Share a game

**File → Package game** saves the scene and writes `build/<name>/` and
`build/<name>-linux.tar.gz` inside the project. The package contains the player,
your assets and the compiled scripts, but no sources. Set the window size under
**Edit → Project settings**. Build servers can use
`./build/vke-editor --package <project> [output folder]`.

Players need a Vulkan driver and a distribution at least as new as the one you
packaged on. The game contains open-source libraries, so ship their license
texts with it. In a packaged game F11 toggles fullscreen, and Esc quits unless
one of your input actions uses it.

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
[`VulkanEngine/docs/CompiledGames.md`](VulkanEngine/docs/CompiledGames.md) is the API reference.

## Repository layout

```
.
├── CMakeLists.txt          # root build: engine, editor, games and tests
├── run.sh                  # configure, build and launch the editor
├── tests/                  # engine and editor tests, all without a window
└── VulkanEngine/
    ├── engine/             # the vke library: public headers in include/vke/
    ├── editor/             # vke-editor and its project templates
    ├── player/             # vke-player, which runs packaged games
    ├── assets/shaders/     # engine GLSL shaders, 2D sprite shaders included
    ├── projects/           # sample games, one folder each
    ├── samples/sprite2d/   # the original standalone 2D engine sample
    ├── tools/cli/          # vke, the command-line tool and MCP server
    ├── tools/agentbench/   # tasks that measure how well agents can use VKE
    ├── tools/rendezvous/   # PIN introduction server for internet play
    ├── docs/               # topics for agents, guides, plans, screenshots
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

The tests run without opening a window:

```bash
cmake --build build
ctest --test-dir build -j4 --output-on-failure
```

The `editor_*` tests drive the real editor with synthetic mouse and keyboard
input. They need GLFW 3.4 and Vulkan. Offscreen images work without a display
server or the Vulkan headless surface extension. `VKE_TEST_SHOTS=<folder>` makes them save
screenshots. `VKE_HEADLESS=1` runs any VKE program this way.

## About this project

VKE is an experimental engine written by AI. Expect rough edges, missing
features and breaking changes, and don't rely on it for production work.
