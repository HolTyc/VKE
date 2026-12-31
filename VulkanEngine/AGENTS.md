# AGENTS.md — VKE

VKE is a small C++20/Vulkan game engine for Linux with an editor and a command-line tool for AI agents. Which part do you need?

| Task | Read |
| --- | --- |
| Make or change a game that is an editor project (has a `project.json`) | The `AGENTS.md` inside that project, and `vke docs`. Its topics are the files in [docs/topics](docs/topics/) |
| Change a compiled game in `projects/<name>/` (has a `CMakeLists.txt`) | [docs/CompiledGames.md](docs/CompiledGames.md) |
| Change the engine, editor or tool | This file, then the headers in `engine/include/vke/` |
| Understand the plans | [docs/AgentPlan.md](docs/AgentPlan.md), [docs/EditorPlan.md](docs/EditorPlan.md), [docs/Progress.md](docs/Progress.md) |

Engine changes need the owner's order. While making a game, write a request to the project's `ENGINE_REQUESTS.md` instead.

## Build and test

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release    # in the repository root. New test or project folders need this again
cmake --build build -j$(nproc)
ctest --test-dir build -j4 --output-on-failure
```

- A **Debug** build enables the Vulkan validation layers. Use one for every change to rendering. Messages start with `[vulkan]`.
- `VKE_HEADLESS=1` runs without window and sound device. `VKE_SCREENSHOT=/tmp/f.ppm` writes frame `VKE_SCREENSHOT_FRAME` (default 90).
- `./build/vke --project DIR check | test | shot` is the quickest way to try a change on a real project. Use copies of the templates.
- `VKE_TEST_SHOTS=DIR ./build/editor-workflow-tests activity` writes pictures of the editor. Look at them after changing it.
- Do not edit sources while a build runs: the object file can end up newer than your edit and stay wrong.

| Tests | Cover |
| --- | --- |
| `tests/EditorWorkflow.cpp`, `EditorDriver.hpp` | The real editor, driven with synthetic input |
| `tests/Cli.cpp` | The `vke` tool as a process: crashes, repeatable runs, MCP, kills |
| `tests/Schema.cpp`, `SceneFormat.cpp`, `Collaboration.cpp` | Files: checking, loading, prefabs, merging, undo. No GPU |
| `tests/Gameplay.cpp`, `GameFeatures.cpp` | Physics, input, sound, UI, tilemaps, art checks |

## Where things are

| Folder | Content |
| --- | --- |
| `engine/include/vke/` | Public API. Scripts see `Script.hpp`, playtests `Test.hpp` |
| `engine/src/{scene,serial,tools,script}`, parts of `core`, `game` | `vke-core`: no Vulkan, GLFW or ImGui. The list is in `CMakeLists.txt` |
| `engine/src/{render,vulkan,net,editor}` | The rest of the `vke` library |
| `editor/src/` | `vke-editor`. `Project` and `Package` are shared with the tool and the player |
| `editor/templates/<name>/` | New-project templates: a `template.json` and the project files |
| `tools/cli/` | `vke` (commands, MCP) and `vke-runner`, the only process that runs project code for the tool |
| `player/` | `vke-player`, which becomes a packaged game |
| `assets/shaders/` | Engine shaders, compiled at build time |

## Rules

1. **The files are the project.** Nothing important lives only in the editor or a server.
2. **One implementation.** Editor, tool and MCP server call the same functions.
3. **No silent fallbacks.** Report file, entity, field and a suggestion.
4. **The same input gives the same result.** Game code uses `vke::random()` and fixed steps, never the clock.
5. **`vke-core` stays free of Vulkan and GLFW**, so that `vke check` needs no graphics driver.

## Common changes

**A component or field.** Struct in `Components.hpp`, one entry with description, unit and range in `engine/src/serial/ComponentFields.hpp`. Reading, writing, `vke schema`, `vke check` and the Inspector follow from it. New fields that most scenes do not use get `omitDefault`. Raise `VKE_SCRIPT_ABI` in `Script.hpp` when the layout of anything scripts see changes.

**A feature for games.** It needs a schema entry, a topic in `docs/topics/` (at most 80 lines, for an agent that knows Unity but not VKE), a test, and a use in a template.

**A command.** `tools/cli/Commands.cpp` and the catalog in `Mcp.cpp`. Results are JSON with `ok`. Errors use the format of `ProjectCheck.cpp`.

**A shader.** The declarations of `GlobalUBO`, `Light` and the push constants must match `Renderer3D.hpp` in every shader, and shaders of existing projects rely on them. Append, never reorder.

## Known traps

- Script libraries are loaded with `dlopen`. A `std::function` or pointer that a script leaves in the engine is invalid after unloading. `GameRuntime::stop` clears the known places.
- Anything run by `Scene::forEach` or a collision callback may destroy entities. Look them up again by id.
- `Scene::forEach` skips entities that are switched off. Use `forAll` for what has to reach everything, such as saving, reloading and cleaning up. Loops over `entities()` have to ask `active()` themselves.
- Call `renderer().waitIdle()` before freeing something drawn in the last two frames. `SceneSerializer::deserialize` does.
- Window, post-process and portal views use passes from `createScenePass`. Pipelines are shared between them, so change all or none.
- The swapchain is UNORM, so shaders convert to sRGB themselves.
- Editor and player resolve engine symbols for scripts from their own executable: `ENABLE_EXPORTS` and whole-archive linking.
- `vke-player` defines its own `vke::buildPaths()`, so that no path of the build machine ends up in games.
- Scene ids are permanent. Prefab instances derive the ids of their members from the instance id and the id in the file.
