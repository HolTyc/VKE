# VKE editor improvement plan

Keep one small editor for both project types. The first screen should take the user straight to a playable template or their last project. In a project, keep the scene visible while the user finds an object, edits it, tests it and saves.

## Starting point before the redesign

- The editor placed independent ImGui windows at fixed coordinates. The renderer projected to the whole window, so the Inspector and Project browser covered parts of the scene.
- The hierarchy was the only way to select an object. The scene gave no selection feedback, and positioning required editing numbers. The stats window counted the editor camera.
- Script properties, sprites, static meshes, lights and cameras already survived a scene save and reload. Play used a snapshot, but ordinary edits had no history and switching projects could discard work.
- The scene was a flat list with session-local IDs, and the scene format and Inspector exposed only some of the renderer’s material and animation features. The sample games implemented their own gameplay, collision and audio behavior, and still do.

## Implemented · everyday editing

[Launcher](images/launcher.png) · [2D workspace](images/editor-2d.png) · [3D workspace](images/editor-3d.png) · [Controls](../../README.md#edit-a-scene)

| Area | Work | Acceptance check |
| --- | --- | --- |
| Start | Make 2D and 3D choices visually distinct, show recent project paths and validate new project locations. | Create each starter, quit and reopen it in one click. |
| Layout | Fit the camera to the visible scene. Give the hierarchy, Inspector, Project and Console predictable places. Put infrequent actions in menus. | Resize to laptop dimensions, hide the bottom panel and verify that the scene stays centered and circles stay round. |
| Scene | Add search, viewport selection, world axes, movement handles, framing and a switchable grid. | Pick a rotated sprite or a mesh, move it with snapping and frame it without changing the game camera. |
| Editing | Add duplication, undo/redo, a saved-state indicator and prompts before replacing unsaved work. | Change a script field, duplicate, delete, undo, play, stop and save. Reopening must preserve the edits and exclude the editor camera. |

## Implemented · from scene to released game

Every row is covered by an automated test that drives the real editor (`tests/EditorWorkflow.cpp`), with the parts that need no GPU in `tests/SceneFormat.cpp` and `tests/Gameplay.cpp`.

| Milestone | Work | Acceptance check |
| --- | --- | --- |
| Transform tools and recovery | Rotation and scale handles, local axes, multi-select, configurable snapping, picking by triangle, atomic saves and recovery after a crash. | An interrupted save keeps the old file. Rotating several objects is one undo step. A killed editor offers the unsaved scene. |
| Reusable scenes | Persistent IDs with migration of version 1 scenes, parenting, local/world conversion and prefabs with explicit overrides. | Reparenting preserves the world pose, cycles are rejected and duplicates refer to their own copies. |
| Assets and components | References that follow renames, missing-file reports, drag and drop, image previews, material textures and tiling, and a clip picker for skinned models. | A textured, animated character survives save, restart and Play. |
| Gameplay foundation | Input actions, a fixed step with interpolation, 2D and 3D bodies, colliders, triggers, callbacks and audio sources. | The Pickup Game template is won in the same time at 30, 60 and 144 fps. |
| Test and release loop | Incremental background builds, errors that open their line, pause and single steps, and packaging with a standalone player. | A packaged game runs in a clean container that has only a Vulkan driver. |

## Known limits

- Only dynamic 3D props can [tumble](topics/physics.md#moving). There are no joints.
- The members of a prefab instance cannot get another parent before **Unpack**, which also unpacks nested prefabs.
- Packages are for Linux, and need a distribution at least as new as the one they were made on.

## Done since then

Nested prefabs, Inspector edits for several entities, loading scenes from scripts, and reloading changed images, models, sounds and shaders. [AgentPlan.md](AgentPlan.md) continues from here, and [Progress.md](Progress.md) records what was built.

Keep advanced tools hidden until relevant to the selected entity or project type. Retain the lightweight in-game overlay for applications that embed the engine.

## Wishes of the game agents

The [implementation report](Progress.md) collected these requests from [Lantern Moth](../projects/lantern/ENGINE_REQUESTS.md), [Snow Fort](../projects/snowfort/ENGINE_REQUESTS.md) and [Candle Crypt](../projects/crypt/ENGINE_REQUESTS.md). The game names show which of the three asked for each change.

| Status | Wish | Games | Acceptance check |
| --- | --- | --- | --- |
| Done | Read another entity’s [script](topics/scripts.md#sharing-values) with `entity.script<T>()` and configure a spawned prefab | Lantern, Snow Fort | A thrower sets a ball’s range before its first `onStart`. A playtest reads the same instance and gets null for an absent script. |
| Done | Move the mouse in [playtests](topics/playtests.md) with `moveMouse(dx, dy)` | Crypt | `cli_details` compares the First Person template’s native `MouseLook` test with a JSON replay. Both turn a captured camera by the same amount. |
| Done | [2D lights and shadows](topics/lights.md), and [tile pictures](topics/sprites.md#tilemaps) | Lantern | `rendering` moves a light past a hedge and checks that its shadow follows. `world_shapes` compares shadows in random mazes with walking along each ray. `game_features` picks a tile from a sheet in the Inspector. |
| Done | Keep [music](topics/audio.md) across scene changes. Other values stay in the [session](topics/levels.md) | Lantern | `cli_music` starts a route in Courier and restarts it twice. The persistent tune starts once. `gameplay` checks that sounds of the old scene stop. |
| Done | Set [button focus and style text](topics/ui.md) with outlines, shadows and panels | Snow Fort, Crypt | Focus a newly enabled Start button and activate it with Enter or a gamepad. Verify readable labels over snow and subtitles on a dark panel. |
| Done | Convert world positions to screen coordinates with [`worldToScreen()` and `ui.follow`](topics/ui.md#labels-that-follow-a-player) | Snow Fort | `game_features` checks projection, drawing and button clicks as the camera, player and viewport change. Firefly Pond labels each player's frog. |
| Done | Describe gates and lifts to `vke level` with a [`levelHint`](topics/senses.md#mistakes-in-a-level) | Crypt | `world_senses` declares an open gate and a lift, and the exit check passes. An unrelated trigger still fails, and so does a lift that ends in the air. |
| Done | Measure scene performance without a window with [`vke bench`](topics/rendering.md#speed) | Crypt | `cli_bench` measures a chosen scene, time and resolution. It reports milliseconds of scripts, drawing and GPU, with draws, objects and triangles, and writes no pictures. |
| Done | Create an [empty 2D project](topics/project.md) with `vke new DIR --2d` | Snow Fort | The project passes `vke check` and starts with one orthographic camera and no sun. |

`cli_templates` checks script lookup and project creation, and `cli_server` creates the 2D project through MCP. [Firefly Pond](../editor/templates/fireflies/scripts/Pond.cpp) gives each spawned firefly a reference to its pond. Its [menu](../editor/templates/fireflies/scenes/main.scene) shows button focus, a title outline and shadow, and a background behind the PIN. `game_features` checks focus changes, UI serialization and drawing.

### Additional [Moebius requests](../projects/moebius/ENGINE_REQUESTS.md)

| Status | Wish | Acceptance check |
| --- | --- | --- |
| Done | [Collision layers and ray filters](topics/physics.md#collision-layers-and-rays) (P2) | `gameplay` checks excluded contacts, triggers and filtered rays in 2D and 3D. The Portal gun sees the wall behind a loose cube. |
| Done | [Turn individual bones](topics/animation.md#turning-a-bone) (A1) | The First Person scout watches the player while walking. `rendering` checks that the offset survives a clip transition without accumulating. |
| Done | [Switch an entity and its children off](topics/pause.md#switching-entities-off) (S2) | `world_callbacks` and `rendering` switch a parent off and check that scripts, collisions, lights and drawing of its children stop. On again, each child has its own setting. `network_replication` checks that other players see the same. |
| Done | [Pause and time scale](topics/pause.md) (S4) | `cli_time` pauses a game while its menu responds, resumes at half speed and checks the movement after one second. The First Person template has a pause menu. |
| Done | Positional one-shot sound with [`audio().playAt(clip, position)`](topics/audio.md) (S7) | `gameplay` checks that moving the camera away makes a fixed sound quieter and that the sound falls silent beyond its range. |
| Done | [Attach objects to bones](topics/animation.md#things-in-a-hand) (A3) | `rendering` checks that a held item follows the hand through a clip transition and keeps its offset. The First Person scout carries a lantern. |

### [Science Lab requests](ENGINE_REQUESTS_sciencelab.md) · implementation

The engine changes are opt-in except for opaque draw order and saving local script additions. Science Lab lives outside this checkout. The checks use copies of its showcase and props. The game's filter and carrying scripts still use their original workarounds. The project has an integration guide in `ENGINE_UPDATES.md`.

| Request | What changed | How to check |
| --- | --- | --- |
| [Instance scripts](topics/prefabs.md) | Component overrides already worked. A complete script at the next numeric index now works too. Saving new slots writes an `append` array so later additions in the prefab reach every instance. | `schema` edits one of two instances, rejects a gap, changes the inherited script and grows the prefab. Both instances receive the update. |
| [Free camera](topics/senses.md) | `vke shot --from 3,3,14 --to 0,4,0 --fov 38` uses a temporary camera. CLI and MCP share validation. | `cli_details` checks vertical aim, negative coordinates and invalid options. `cli_server` requests a free-camera PNG. The example frames the gallery in `scenes/showcase.scene`. |
| [Filter preview](topics/shaders.md) | **View → Post-process** toggles the loaded project filter. Play starts its own clock and Stop restores the preview. A reload during a frame defers replacement until the submission completes. | `editor_activity` exercises both settings across Play/Stop. Inspect the `surface-preview` screenshot and the unfiltered editor controls. |
| [Near objects first](topics/rendering.md#speed) | Each view sorts opaque groups by the closest visible bounding box and instances within each batch by distance. Glass still draws back to front. | Compare the two showcase orders below. Keep watching the CPU cost, p99 and batching on other GPUs. |
| [Depth and face data](topics/shaders.md#depth-and-per-face-data-in-3d) | `postProcess.data` adds per-sample depth and RGBA16F at bindings 1 and 2. `surfaceAt` returns the nearest depth and matching data. Opaque shaders with a location 1 output draw after untagged occluders. | `rendering` checks diagonal edges, glass, opaque occlusion, mid-frame reload and turning the filter off. A temporary version of the ink filter used the helper for face IDs. |
| [Tumbling props](topics/physics.md#moving) | `rigidBody.tumble` and world-space `angularVelocity` enable contact torque, friction and collider-based inertia. The First Person sphere opts in. Script ABI is 17. | `gameplay` checks rolling, centered and off-center impacts, rest, interpolation and script rotation. With spin enabled on copied Science Lab props, the cup, crate and barrel settled on their sides and held their poses at 4, 8 and 12 seconds. |

#### Showcase measurements

Three paired runs per order on the Radeon 780M, 1280×720, seed 1, 180 frames after one second. Each cell gives the median of three runs in milliseconds. The hall-first copy moves pillars, floor, walls and ceiling ahead of the engine and enemies.

| Order | Frame median before → after | Frame p99 before → after | CPU draw median before → after |
| --- | --- | --- | --- |
| Existing file | 17.725 → 17.787 | 22.822 → 24.311 | 1.697 → 1.328 |
| Hall first | 18.309 → 18.000 | 24.732 → 23.005 | 1.433 → 1.247 |

The GPU set the frame time. All runs drew 236 objects in 128 draws. The difference between file orders shrank. The existing order has no clear speed gain and its p99 rose. At one second, 100 pixels in the original order and 74 in the hall-first copy differed out of 921,600. Further work on a depth prepass needs evidence that its extra geometry cost pays off.

#### Verification · 31 December 2026

All 42 Release CTest cases passed. Debug `rendering`, `editor_portals` and `editor_activity` passed on the Radeon 780M without Vulkan validation messages. The preview screenshot shows the diagnostic filter confined to the scene. The [Basic 3D example](../editor/templates/basic3d/Surfaces.md) produced both shots and passed `vke check` and `vke test`. A fresh copy of Science Lab passed `vke check` and all nine playtests.

#### Remaining checks

Compare hardware and memory costs before enabling extra targets by default in a template. Test very fast rotation against thin obstacles and judge the feel of pickup and release with tumbling enabled in the game. Translation uses swept tests. Rotation advances in fixed steps.

### ScienceLab follow-up · 31 December 2026

The second request list lives in the game's `ENGINE_REQUESTS.md`. The first list above remains as history. The integration notes and two-GPU flicker measurements are in ScienceLab's `ENGINE_UPDATES.md`. Script ABI is now 18.

| Request | Implementation and checks |
| --- | --- |
| [Sleeping and cylinders](topics/physics.md) | Supported tumbling props settle after a quiet interval. Flat-ended cylinders use circular support, swept collision, ray tests and solid-cylinder inertia. The throw and heap tests passed without script settling, both with the original cup and a single cylinder. |
| [Frame rates](topics/playtests.md) | Native tests can select 165 fps while physics stays at 60 Hz. A short run warns even when it rounds to zero. |
| [Large scenes](topics/rendering.md#large-scenes) | Materials can cull back faces. Meshes have distance levels and light layers. Marked opaque cubes hide fully covered bounds in the main view. Cameras can opt into reversed depth. The [template walkthrough](../editor/templates/basic3d/Surfaces.md) crosses a distance threshold with 1 mm camera steps. |
| [Filters](topics/shaders.md) and [capture](topics/senses.md#pictures) | Filters receive the active lens. CLI and MCP can capture a numbered series without advancing simulation. Offscreen Vulkan images remove the presentation requirement. Stationary captures had zero blinking pixels in the showcase on NVIDIA and AMD. |

The Release suite passed 42/42. Debug rendering, portal and editor activity tests passed with Vulkan validation on the RTX 5070. The unmodified game copy passed all 14 playtests.
