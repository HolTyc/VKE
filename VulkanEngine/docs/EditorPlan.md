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

- Bodies move but do not tumble. There are no mesh or capsule colliders and no joints.
- Prefabs cannot contain other prefabs. Applying overrides leaves out children that were added in the scene.
- Multi-select edits transforms together, but the Inspector edits one entity.
- Changes to an image or model on disk show up after reopening the project.
- Packages are for Linux, and need a distribution at least as new as the one they were made on.

## Next candidates

1. Nested prefabs, and Inspector edits that apply to every selected entity.
2. Loading another scene from a script, so that games can have levels and menus.
3. Reloading changed images, models and shaders while the editor is open.

Keep advanced tools hidden until relevant to the selected entity or project type. Retain the lightweight in-game overlay for applications that embed the engine.
