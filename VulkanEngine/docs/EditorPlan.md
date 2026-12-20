# VKE editor improvement plan

Keep one small editor for both project types. The first screen should take the user straight to a playable template or their last project. In a project, keep the scene visible while the user finds an object, edits it, tests it and saves.

## Starting point before the redesign

- The editor placed independent ImGui windows at fixed coordinates. The renderer projected to the whole window, so the Inspector and Project browser covered parts of the scene.
- The hierarchy was the only way to select an object. The scene gave no selection feedback, and positioning required editing numbers. The stats window counted the editor camera.
- Script properties, sprites, static meshes, lights and cameras already survived a scene save and reload. Play used a snapshot, but ordinary edits had no history and switching projects could discard work.
- Two engine limitations remain. The scene is a flat list with session-local IDs, and the scene format and Inspector expose only some of the renderer’s material and animation features. The sample games also implement their own gameplay, collision and audio behavior.

## Implemented · everyday editing

[Launcher](images/launcher.png) · [2D workspace](images/editor-2d.png) · [3D workspace](images/editor-3d.png) · [Controls](../../README.md#edit-a-scene)

| Area | Work | Acceptance check |
| --- | --- | --- |
| Start | Make 2D and 3D choices visually distinct, show recent project paths and validate new project locations. | Create each starter, quit and reopen it in one click. |
| Layout | Fit the camera to the visible scene. Give the hierarchy, Inspector, Project and Console predictable places. Put infrequent actions in menus. | Resize to laptop dimensions, hide the bottom panel and verify that the scene stays centered and circles stay round. |
| Scene | Add search, viewport selection, world axes, movement handles, framing and a switchable grid. | Pick a rotated sprite or a mesh, move it with snapping and frame it without changing the game camera. |
| Editing | Add duplication, undo/redo, a saved-state indicator and prompts before replacing unsaved work. | Change a script field, duplicate, delete, undo, play, stop and save. Reopening must preserve the edits and exclude the editor camera. |

## Next milestones, in order

1. **Finish transform tools and recovery.** Add rotation and scale handles, local axes, multi-select, configurable snapping and precise triangle picking for imported models. Write saves through a temporary file and offer recovery after a crash. Test interrupted saves and a multi-object transform as one undo step.
2. **Make scenes reusable.** Introduce persistent entity IDs with a migration for version 1 scenes. Add parenting, local/world transform conversion and prefabs with explicit overrides. Verify reparenting preserves world pose, cycles are rejected and duplicate instances have independent references.
3. **Connect assets to components.** Track references across renames and report missing files. Add drag-and-drop from Project, texture previews, persisted material textures/tiling and a clip picker for skinned GLBs. Test a textured, animated character through save, restart and Play.
4. **Build a small gameplay foundation.** Start with named input actions, a fixed step, 2D colliders, triggers and collision callbacks. Follow with 3D bodies and audio sources using the same component and script conventions. Prove it with a playable pickup scene that behaves consistently at different frame rates.
5. **Shorten the test and release loop.** Compile scripts in the background, surface file and line errors in Console, add pause and single-frame stepping, then package a project with a standalone player. Verify a clean Linux machine can launch it without the editor or source tree.

Keep advanced tools hidden until relevant to the selected entity or project type. Retain the lightweight in-game overlay for applications that embed the engine.
