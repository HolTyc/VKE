# VKE agent plan

Make VKE an engine where AI agents do most of the work on a game, and a person directs, adjusts and takes over in the editor at any time.

Status: implemented on 2026-12-30, apart from the points that need the owner or many paid benchmark runs. [Progress.md](../../Progress.md) says what was built, how it was checked and what is open. The text below is the plan as it was written.

## Is it a good idea?

Yes, as a new layer on the existing engine. A rewrite would throw away the parts that already suit agents.

**Why it can work**

- An agent works well when it can change something, see the result and correct itself, quickly and without a person. VKE is close to that: projects are text files, scripts build in under a second and the engine runs without a window.
- The engine is small enough for an agent to understand and fix.
- Large engines keep much of their state in editor-managed files that are hard to edit as text. A small engine designed around text files, strict checks and automated playtests can be better at this one thing, even with far fewer features.

**What can go wrong**

- **Agents judge correctness better than fun.** They can prove that a level can be finished. A person still has to decide whether it feels good, so the editor stays a full tool and does not become a viewer.
- **Agents know Unity and Godot from training, but not VKE.** Short documentation, precise errors and a small, regular API have to make up for that.
- **Tools nobody measures get worse unnoticed.** Without a fixed set of agent tasks to repeat, we would only guess that a change helped. That is why the benchmark comes before the features.
- **Scripts are native code.** A script bug can crash the process, and scripts run with the user's rights. The plan contains crashes, but it is not a security sandbox.

## Decisions

Chosen by the project owner:

| Question | Decision |
| --- | --- |
| How agents connect | External agents (Claude Code, Codex and others) through a command-line tool and an MCP server. No AI API, keys or chat inside the engine. |
| Agent edits while the editor is open | Applied live, marked as the agent's, and undone one whole task at a time. |
| Existing engine | Evolve it. Editor projects become the main way to make games. The games in `projects/` keep building but get no new features. |
| First games | Small 2D games and multiplayer games. 3D follows in Phase 7. |
| Benchmark | Run by Codex. The engine work is done with Claude Code, so a different agent checks that the tools suit more than one. |
| Engine changes during game work | Not allowed. Agents only suggest them. |
| Art | The person supplies it. Agents may redraw it so that everything shares one style. |
| Platform for finished games | Linux only. Export to the URX console is a separate bonus project, see [UrxPlan.md](UrxPlan.md). |
| Internet play without setup | Not needed. Local network and direct addresses are enough. |

Following from those:

| Question | Decision | Reason |
| --- | --- | --- |
| Script language | Stay with C++ | Four scripts compile in 0.8 s and one changed file in 0.7 s, so a scripting language would add little speed and a second API. |
| Source of truth | Files on disk | Every agent can already edit files. Command, MCP and direct edits all follow one path. |
| CLI or MCP first | CLI first, MCP as a thin adapter over the same functions | Agents with a shell can use the CLI at once, and it also works in CI. |
| Undo storage | VKE's own checkpoints in `.vke/history/` | Projects do not have to be git repositories, and VKE never touches the user's commits. |

## Starting point

Checked on 2026-12-29 at commit `54640a5` by reading the code and running that build.

### Already there

| Piece | Where |
| --- | --- |
| Running without a window or sound, with screenshots | `VKE_HEADLESS`, `VKE_SCREENSHOT`, `Renderer3D::screenshot` |
| Advancing a game one frame at a time with a chosen time step | `Application::step(dt)` |
| Simulated input by binding name | `Input::source` |
| A scripted player that wins the Pickup template, with exactly repeatable results | `playPickup` in `tests/EditorWorkflow.cpp` |
| Reading and writing scenes without a GPU | `SceneSerializer(Scene&, root)` |
| Permanent entity ids and minimal differences between entities | `Scene::findByUuid`, `scenejson::diffEntity` |
| Script check and packaging from the command line | `vke-editor --compile-test`, `--package` |
| All 13 tests pass, in 8 seconds | `ctest --test-dir build -j4` |

### What blocks agents today

| Problem | What was found | Fixed in |
| --- | --- | --- |
| Work can be lost | The editor watches scripts but not scenes, prefabs or `project.json`. If an agent edits the open scene, the next **Ctrl+S** overwrites it without a warning. | Phase 3 |
| Mistakes are silent | A test scene had a misspelled field, a wrong value type, an unknown component, an unknown script, an unknown shader and a missing model. The player reported only the missing model. Saving also drops the fields it does not know. | Phase 1 |
| Crashes explain nothing | A null pointer in a script ends the player with "Segmentation fault". The editor loads scripts into its own process, so the same bug takes the editor down. | Phases 1 and 3 |
| The playtest is out of reach | Simulated input and stepping exist only in the C++ tests of the engine, not for projects. | Phase 2 |
| Components are described several times | The struct, reading, writing and the Inspector are separate hand-written code. There is no list an agent can query. | Phase 1 |
| Reading costs too much | `AGENTS.md` and `Scripting.md` total over 41 KB. The Pickup scene needs 424 lines for 15 entities, and writing short arrays on one line brings that to 248. | Phase 1 |
| 2D games lack basics | No scene switching, sprite animation, tilemaps or buttons. Changed images need the project reopened. | Phase 4 |
| 2D multiplayer shows nothing | A network spawn carries a mesh and material, but 2D scenes draw only sprites. Prefabs and script values are not replicated either. | Phase 5 |
| Multiplayer cannot be tested repeatably | `Network` reads the real clock and always uses real UDP sockets. | Phase 5 |

## How it fits together

```text
   Person                          Agent (Claude Code, Codex, ...)
     │                                │ shell            │ MCP
     ▼                                ▼                  ▼
 vke-editor                        vke <command>  ◄──  vke mcp
     │        ┌───────────────────────┤
     ▼        ▼                       ▼
 shared tools library             game process, one per run
 schema · check · edit · tasks    headless · stepped · may crash
     │                                │
     ▼                                │
 project files  ◄─────────────────────┘ reads
 scenes · prefabs · scripts · tests · project.json
```

Rules that hold everywhere:

1. **The files are the project.** Nothing important lives only in the editor or in a server.
2. **One implementation.** The editor, CLI and MCP server call the same functions.
3. **An agent's game never runs inside the editor process.**
4. **No silent fallbacks.** Anything ignored or replaced is reported with the file, entity, field and a suggestion.
5. **Every result can be read by a program.** Commands print JSON with `--json` and short text otherwise.
6. **The same input gives the same result**, so that a failure can be reproduced.

### The `vke` command

| Command | What it does |
| --- | --- |
| `vke new <dir> --template pickup` | Creates a project, including its agent instructions. |
| `vke check` | Validates everything without a GPU: JSON, fields, types, references, scripts, shaders, input names. |
| `vke build` | Compiles scripts and shaders. Errors have a file, line and message. |
| `vke schema [component\|script]` | Lists fields with types, defaults, ranges and one-line descriptions. |
| `vke docs [topic]` | Prints one short topic, for example `physics` or `multiplayer`. |
| `vke scene list\|get\|edit` | Outlines a scene, reads chosen entities, or applies several changes atomically. |
| `vke shot [--entity Player] [--at 2.0]` | Writes a PNG, optionally after some seconds of play. |
| `vke play --input <file>` | Runs a scripted input timeline and reports events, final state, warnings and pictures. |
| `vke test [name]` | Runs the project's playtests. |
| `vke task begin\|end\|list\|undo` | Groups changes so that they can be undone together. `--copy` works in a separate copy. |
| `vke art check` | Compares redrawn pictures with their originals. |
| `vke status` | Shows the open scene, the person's selection, unsaved edits, conflicts and notes. |
| `vke package` | Same as **File → Package game**. |
| `vke mcp` | Serves these operations over standard input and output. It opens no network port. |

Exit codes: 0 success, 1 the project has a problem, 2 wrong usage, 3 the game crashed or hung.

An error should be enough to fix the problem without another lookup:

```json
{
  "severity": "error",
  "code": "unknown-field",
  "file": "scenes/main.scene",
  "entity": {"id": "000000000000a009", "name": "Player"},
  "path": "/transform/positon",
  "message": "transform has no field 'positon'",
  "suggestion": "position"
}
```

### Playtests

Playtests are C++ files in `tests/`, built like scripts. The test drives the clock, so it reads from top to bottom:

```cpp
#include <vke/Test.hpp>

VKE_TEST(PlayerCanJumpOnFirstPlatform) {
    load("scenes/main.scene");
    hold("move_x", 1);
    run(0.6f);
    press("jump");
    run(0.8f);
    release("move_x");
    expect(entity("Player").worldPosition().y > -1.0f, "stands on the platform");
    shot("on-platform");
}
```

A failure reports the expectation, the game time, the positions of the entities involved and a picture. `vke play` takes a JSON timeline for quick experiments and has no conditions, so that it does not grow into a second scripting language.

### How many agents

Start with one. Add another only when there is work that touches different files.

| Game | Agents | Split |
| --- | --- | --- |
| Small 2D game | 1 | One agent does everything. A fresh one reviews and plays the result at the end. |
| Several levels, or multiplayer | 2 to 3 | A lead who also writes gameplay, one for levels, one for art. |
| Larger 3D game | 3 to 4 | The same, plus one for characters and animation or for testing. |

More than four is unlikely to pay off: the person has to review everything, and merging and explaining start to cost more than the extra hands bring. These numbers are a judgement, not a measurement. Phase 3 tests them by giving the same job to one agent and to three.

Rules for a team:

- **One owner for each file.** Levels are separate scenes and reusable things are prefabs, so owners rarely overlap.
- **One copy of the project for each agent.** All scripts of a project form one library, so one agent's half-written script would stop everyone else's build. `vke task begin --copy` makes the copy and `end` merges it back after `vke check` and `vke test` pass.
- **The lead merges and talks to the person.** The others report to the lead.
- **Shared intent is written down** in `GAME.md` (what the game is) and `art/STYLE.md` (how it looks), because agents do not share memory.

### Suggesting engine changes

While making a game, an agent can write only inside the project. If the engine lacks something, it adds an entry to `ENGINE_REQUESTS.md`: what it needed, the workaround it used and a proposal. The person decides, and engine work happens as a separate task in this repository.

### Redrawing art in one style

1. The person's originals go to `art/source/` and are never changed.
2. The person and the agent agree on `art/STYLE.md`: palette, outline, light direction, pixel size, and three to five approved example pictures.
3. An agent that can generate images redraws the originals into `assets/`, always with the examples as reference. Codex 0.179 has image generation enabled. The engine itself contains no image model.
4. `vke art check` compares each result with its original: size, transparency, position of the content, frame grid and palette.
5. The editor shows original and result side by side. The person accepts, rejects or adds a note.

Single pictures suit this well. Animation is the difficult part, because generated frames tend to differ from each other. Redraw a whole sprite sheet as one picture, and prefer moving separate parts (arm, body, weapon) over drawing many frames. For 3D models this covers textures and colors, not the shape.

## Phases

Each phase is useful on its own. Finish its acceptance checks, then repeat the benchmark, before starting the next one.

### Phase 0 · Baseline

- Write 10 benchmark tasks with hidden checks: six for 2D, two for multiplayer, two that repair a broken project. Examples: "add a double jump", "make a second level", "the lift drops the player, fix it".
- Add `tools/agentbench/`, which gives a fresh project copy to `codex exec --json` and records success, time, tokens and tool calls. Each task runs three times. Store the Codex version and model with the results, since either can change the numbers.
- Put the engine's instructions into each project copy as `AGENTS.md`, or the baseline measures missing instructions. Codex stops adding instruction files at 32 KiB in total by default, and the engine's file is already 28 KB. Keep the hidden checks outside the folder it can read.
- Run one task first to see what it uses, then decide whether the full set is affordable.
- Run it on the engine as it is now. This is the number to beat.
- Remove files that should not be in git: the `.un~` backups, `imgui.ini`, and the compiled `templates/multiplayer/.vke/scripts.so`.

**Done when** two runs on the unchanged engine give comparable results and the baseline is stored in `docs/`.

### Phase 1 · Understandable projects

- **One component description.** A table per component with field, type, default, range, unit and description. It drives reading, writing, validation, `vke schema` and the ordinary Inspector fields. Unusual widgets stay hand-written.
- **Strict checking, tolerant loading.** `vke check` fails on anything unknown. The editor still opens such a file, reports the problem and keeps unknown fields when it saves.
- **The `vke` tool** with `new`, `check`, `build`, `schema`, `docs`, `scene`, `shot` and `package`.
- **Crash reports.** The game runs as a child process with a time limit. After a crash the report contains the script, entity, hook and source line.
- **Compact scenes.** Short arrays on one line and a fixed field order, so files are cheaper to read and changes are easy to compare.
- **A core without Vulkan.** Scenes, physics, input state and script support become a library of their own, `vke-core`. `vke check` then needs no graphics driver.
- **Project shaders.** `vke build` compiles GLSL from the project. Today an editor project has to supply `.spv` files.
- **Short documentation.** Each new project gets an `AGENTS.md` of at most 150 lines and a `CLAUDE.md` that points to it. Details move to `vke docs`. The engine's own `AGENTS.md` is split the same way.

**Done when**

- All six mistakes from the test scene above are reported with the right entity and field.
- A null pointer in a script is reported with its file and line, and an endless loop is stopped.
- Every scene in the repository survives a load and save with no change in content.
- An agent given only `AGENTS.md` and the tool adds a working component to a scene without reading engine sources.

### Phase 2 · Playtesting

- `vke play`, `vke test` and the `vke::Test` API, built on `Application::step` and `Input::source`.
- Repeatable runs: a fixed seed, a `vke::random()` for scripts, and repeatable ids for spawned entities. They currently come from `random_device`.
- `vke::log()` for scripts, and a time-stamped record of contacts, spawns, destroyed entities, sounds and warnings.
- Pictures an agent can use: PNG, a chosen moment, a view framed on one entity, and an option that draws names and colliders.
- Playtests for every template. They double as examples.

**Done when**

- A project test wins the Pickup template, and 20 runs give the same final state.
- Setting the jump speed too low makes that test fail with a message that names the player's height.
- The agent gets the result of a 10-second playtest in under 3 seconds, script build included.

### Phase 3 · Working together

- **Noticing changes.** The editor watches scenes, prefabs, `project.json`, images, models, sounds and shaders, and reloads what changed. During Play, scene changes wait until Stop.
- **Merging.** Unsaved edits and the version on disk are merged by entity id and field. If both changed the same field, the person's value stays and both sides see the conflict. Saving never overwrites a version the editor has not read.
- **Tasks.** `vke task begin "Add double jump"` starts a group and `end` closes it. Changes without a task are grouped until the files have been quiet for a while. The editor keeps a baseline of the project, so edits made with any tool can be undone. Files above a size limit are listed as not restorable.
- **Activity panel.** Lists each task with its changed files and entities. **Show** frames them, **Undo** reverts the task. Later edits by the person are kept, or reported if they overlap.
- **Directing the agent.** The person can pin a note to an entity or place ("this jump is too high") and lock an entity. `vke status` shows notes, locks and the current selection, so "make this one bigger" works. Commands refuse to change locked entities, and direct file edits to them are flagged.
- **Protecting the editor.** A new script library first loads in a child process, which creates every class and runs a few steps. A library that crashes there is not loaded into the editor.
- **MCP server**, with pictures returned as images.
- **Teams.** `vke task begin --copy` and merging back, as described in "How many agents".

**Done when**

- With unsaved edits in the editor, an agent changes another entity on disk and both changes survive a save.
- Undoing a task that touched a scene, a script and a prefab restores all three and keeps a later edit by the person.
- A script that crashes in its constructor leaves the editor running, with the error in the Console.
- Killing the editor or the agent at any moment leaves files that load.
- Two agents finish separate tasks in their own copies, and both merge without lost changes.
- The same job was given to one agent and to three, and time, tokens and quality are recorded.

### Phase 4 · 2D games

In this order, since each makes more kinds of games possible:

1. **Scene switching** from scripts, with values that survive it. This gives levels, menus and restart.
2. **Game UI**: text, image, button and bar as components with anchors, usable with mouse, keyboard and gamepad.
3. **Sprite sheets and animation** with named clips.
4. **Tilemaps** stored as rows of characters with a legend, which an agent can write directly and a person can paint in the editor.
5. **Camera follow** with limits, and simple particles.
6. **Changes to many entities at once** in the Inspector and in `vke scene edit`.
7. **Redrawing art**: `vke art check` and the side-by-side view in the editor.

Every feature ships with a schema entry, a short documentation topic, a playtest and a use in a template.

**Done when** an agent makes a platformer with a menu, three levels, animated characters and an end screen from a one-page description, its playtests finish every level, and a person then repaints a level in the editor without breaking it. A mixed set of ten pictures is redrawn into one style that the person accepts.

### Phase 5 · Multiplayer games

- **Replication that suits agents.** Networked entities spawn from a prefab, which also covers sprites. `VKE_SYNC(member)` replicates a script value from its owner. Existing mesh replication keeps working.
- **Clear authority.** One documented pattern: players own their characters, the host owns the score and shared objects. `vke check` warns about code or prefabs that break it where this can be detected.
- **Replaceable clock and transport** in `Network`. Games keep UDP and the real clock.
- **Tests with several players.** `VKE_TEST(Duel, players = 2)` runs the same test in one process per player. `player()` tells them apart, and `run()` moves all of them forward together. The test runner passes the messages and can add delay and loss from a fixed seed.
- A 2D multiplayer template with its tests.

**Done when**

- A two-player test passes 20 times with the same result, at no delay and at 150 ms with 5% loss.
- A test covers a player joining late and one leaving without notice.
- The same project still connects over real UDP between two processes.

### Phase 6 · Proof

- An agent makes one 2D game and one multiplayer game from written descriptions. A person directs using only notes and the editor.
- Everything that forced the person to edit code becomes a benchmark task or a fix.
- The README and the launcher present the agent workflow as the main way to start.

### Phase 7 · 3D games

Scene switching, UI, playtests and teams from the earlier phases carry over. These parts are missing in 3D:

| Need | Today | Work |
| --- | --- | --- |
| Models that look right | Textures inside `.glb` files are reduced to one color per vertex, so detail is lost. | Real base color and normal textures from the model's materials. |
| Depth and grounding | No shadows and no anti-aliasing | Shadows for the sun first, then for spot lights, and anti-aliasing. |
| Glass, water, effects | Portals added a transparent pipeline, but materials cannot use it. | Transparent materials, sorted by distance, and particles. |
| Larger levels | Every mesh is a separate draw, even outside the view. At most 8 lights and 64 textures. | Skip what is out of view, draw repeated objects together, and choose the most relevant lights for each object. |
| Moving through levels | Box and sphere colliders only. Bodies do not tumble, and there are no joints. | Capsule and level-mesh colliders, and a character controller for steps and slopes. Compare the Jolt library with extending our own physics before deciding. Portals depend on the current physics. |
| Believable characters | Clips switch instantly. | Blending between clips and a small state table (idle, run, jump). |
| Enemies | No pathfinding. | Walkable areas computed from the level, and "go there" for scripts. |

Agents also need better senses in 3D, because one picture does not show depth:

- **Several views at once** (front, side, top) and a picture in which each entity has its own color with a list of names.
- **Questions with numbers as answers**: distance, size, what is below, what is visible from here.
- **Level checks** for floating or overlapping objects, places the player cannot reach and gaps that are too wide.
- **Building blocks.** Levels made of prefabs on a grid are much easier for an agent to place correctly than free-form geometry.

Order: textures, level colliders and character controller, the agent senses, shadows, drawing speed, animation blending, pathfinding, the rest. Add six 3D tasks to the benchmark first.

**Done when** an agent makes a first-person game with three connected levels, textured models, an animated enemy that finds its way to the player and a playtest that finishes it, at 60 fps on the person's computer.

### What gets harder as games grow

| Size | Expectation |
| --- | --- |
| Small 2D or arcade 3D, one main mechanic | Agents can do nearly all of it. |
| Several levels, enemies, menus, two-player | Agents do most of it. The person directs often and tunes how it feels. |
| Many connected systems: inventory, quests, saving, economy | Possible in small steps with tests for every system. Without tests, new features break old ones. |
| Open worlds, realistic graphics, large online games | Outside what this engine aims for, with or without agents. |

The code is rarely the limit. The hard parts are keeping a consistent idea of the game over many sessions, checking how things look and feel, and producing enough good content. `GAME.md`, tests for every system and small tasks address the first two. Content remains the most work for the person.

## Measuring success

| Measure | Goal |
| --- | --- |
| Benchmark tasks solved without help | At least 8 of 10, and never below the previous phase |
| Tokens for each solved task | Half of the Phase 0 baseline |
| Change a script, build, run a 2-second playtest | Under 3 seconds |
| Lost edits, by a person or an agent | None |
| Editor crashes caused by a script that failed its trial load | None |

The goals for the first two rows are estimates. Adjust them once Phase 0 has real numbers.

## Not planned

- A rewrite, a new entity system or a second scripting language.
- An AI API, chat or key management in the engine.
- Several agents editing the same scene at the same time. Merging makes it safe, not efficient. Teams split work by file instead.
- A security sandbox for scripts. Use the agent's own sandbox, and only open projects you trust.
- Phase 7 work before the 2D and multiplayer goals are met.
- New features for the sample games and the standalone 2D sample.
- Consoles and other embedded devices. They have their own [plan](UrxPlan.md), and no phase here waits for it.

## Risks

| Risk | Response |
| --- | --- |
| The component description is a wide change | Convert one component at a time. The existing `scene_format` tests and the load and save check guard each step. |
| Merging is subtle | Build it as a function on JSON with no editor or GPU, and test it with thousands of random edits. |
| Script crashes during Play still end the editor | The trial load catches early crashes, and recovery keeps unsaved work. If it still happens often, move Play into its own process. |
| Running several players in step fails or is slow | Try it with two processes before designing the rest of Phase 5. |
| Playtests pass while the game is dull | Notes and playing it yourself remain part of every task. |

## First steps

Commit the portal feature that is in progress first. It changes the same component, serializer and Inspector code as Phase 1.

1. Remove the stray files and write the 10 benchmark tasks.
2. Run the baseline.
3. Describe `Transform` and `SpriteComponent` in the new table, and use it for reading, writing and `vke schema`.
4. Add `vke check` for those two, then convert the remaining components.
