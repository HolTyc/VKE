# VKE implementation report

Work started 29 December 2026 on clean revision `88edb01` (includes the portal feature). This report tracks [AgentPlan](VulkanEngine/docs/AgentPlan.md) and [EditorPlan](VulkanEngine/docs/EditorPlan.md). The separate console proposal and changes to compiled sample games are outside this run.

## Decisions and constraints

- The owner authorized parallel implementation, two live Codex pilot trials, automated checks before proceeding to 3D, and a temporary 12-hour sleep inhibitor. Manual play, aesthetic approval and human-directed evaluation remain for the owner.
- Work stays in this checkout. No publishing or changes to credentials, permanent power settings or git history.
- A full 30-run measurement per phase, a timed one-versus-three benchmark and an accepted set of ten redrawn originals require separate runs or user input. Do not extrapolate pass rates from the pilot.

## Baseline

- Release configured and built from the repository root. All 14 original CTest cases passed in 30.71 s with four test workers, including the portal suite. The proposal's 13-test count predates the portal commit.
- Saved the initial editor binary, template tree, headers and original instructions in the ignored `build/overnight/original` folder for the pilot.
- Removed the tracked Vim undo files, generated ImGui state and stale multiplayer shared object from the source tree. Local backup copies are under `build/overnight/stray`.

## Phase 0 · Benchmarks

- Added six 2D, two networking, two repair and six 3D tasks, a disposable-copy runner and separate acceptance checks. All sixteen unmodified fixtures correctly fail their task checks.
- Two authorized baseline trials passed the same Bridge edit and script compilation, with 12 tools each. See [measurements](VulkanEngine/docs/AgentBaseline.md) for time and tokens. The grader stays outside the trial folder. A shared-host workspace is not an adversarial read-isolation boundary.

## Interruption and recovery

The first session stopped around 23:51 Prague time on 29 December when Codex reported the account usage limit. This interrupted all three parallel workers. The saved files were still present when work resumed at 09:58 on 30 December. The tests below distinguish completed checks from the partial work that was on disk at that point.

## Project tooling and gameplay integration

- Moved scene data, physics, input binding evaluation, script compilation, tracing and collaboration into a separately linkable `vke-core`. Device polling and GPU asset loading remain in the full renderer. Added a bounded event wait for the editor.
- Added a disposable native worker. It records the active script hook and a crash address, builds a report in the parent and times out a hung child. The editor tries a copy of the exact candidate library before swapping. Native scripts retain the user's rights.
- Added a test API, a fixed-step runner, a seed for scripts and spawned IDs, action and binding input, event logging and PNG captures. The runner can advance without rendering unused frames.
- Added project GLSL builds, template instructions, and packaging exclusions for tests and source art. Project builds use a cache lock. The editor preserves unrecognized script properties.
- First integration builds exposed missing validation declarations and a pointer/reference error in camera framing. Both were corrected. The Release game worker now links.

## Handover to Claude Code · 30 December, 10:05

Codex stopped at its usage limit again. Claude Code continues with the owner's answers from 10:12:

- Commit finished parts directly on `main`. Nothing is pushed.
- Fix all 11 bugs in [ENGINE_REQUESTS](VulkanEngine/projects/moebius/ENGINE_REQUESTS.md) and do the features there that the agent plan also asks for. The rest stays a list.
- Codex stays stopped. The laptop is kept awake until 22:15 by a temporary blocker.
- Three subagents work in their own git worktrees under `build-wt/` (ignored by git): multiplayer, rendering and animation, physics and navigation. The lead does phases 1 to 4, the remaining bugs and integration.
- Phase 7 extends VKE's own physics instead of adding the Jolt library, because portals depend on it.

### What Codex left

Committed as `e0ebc13`. All eight templates pass `vke check` and `vke test`.

- **Fixed:** the only failing test, `schema`, was a stale object file. Codex had changed `SceneSerializer.cpp` while it was being compiled. The code was right, and a clean build passes.
- **Missing at the handover:** documentation topics (`vke docs` was empty), short project instructions, simulated multiplayer, all of Phase 7, most of the Moebius bugs.

### Phases 1 to 4, finished by Claude Code

| Change | Checked by |
| --- | --- |
| `vke docs` with one file per topic. New projects get a 67-line `AGENTS.md` instead of the engine's 28 KB one, with the path of the tool in it. | All 25 examples in the topics compile and pass `vke check` |
| The engine's own `AGENTS.md` went from 28 KB to 5 KB. The reference for compiled games is in `docs/CompiledGames.md`. | |
| Prefabs inside prefabs, with overrides on each level. Cycles are reported. **Apply all** now includes children added in the scene. | `scene_format`, `editor_prefab` |
| Failed playtests report the time and the entities they looked at. | `cli_repeats` |
| Activity panel names entities and fields instead of ids, shows when a task happened, and explains how to start an agent. | `editor_activity` and pictures |
| `run.sh` also builds the `vke` tool. The README leads with the agent workflow. | |

Acceptance checks of the plan, now automated in `tests/Cli.cpp`:

- A null pointer is reported with script, hook, entity, file and line. An endless loop is stopped. Both exit with code 3.
- 21 runs of the Pickup playtest end in exactly the same state. With a jump speed that is too low the test fails and names the player's height.
- A changed script, its build and 10 seconds of play take 0.9 to 1.6 seconds. The goal was 3.
- The tool was killed about 110 times in 300 commands, in three separate runs. Scene, history and locks stayed usable every time.
- The MCP server returns pictures as images and reports wrong arguments.
- All eight templates pass their own playtests straight after `vke new`.

### Moebius bugs

| # | Result |
| --- | --- |
| 2 | Fixed. Play and packaged games drop an input source or network callback that a script left behind. |
| 5 | Fixed. Packages show ř, ě, č, ž and the other European, Greek and Cyrillic letters. |
| 8 | Codex had fixed it. Confirmed by packaging into another folder. |
| 11 | Fixed. Stop restores ambient light, background, post-process values and portal depth. |
| 3 | Fixed with phase 5. |
| 6 | Fixed. A missing or broken shader is reported in the editor, player and tool, and `basic` is used. |
| 9 | Fixed. Images in `.glb` files are decoded as sRGB, so textured models look darker than before. |
| 10 | Fixed. STEP keys jump. |
| 1, 4, 7 | With the physics subagent |

### Phase 5 · Multiplayer, merged at 10:52

Made by a subagent, reviewed and merged. All 30 tests pass on `main`.

- Networked prefabs, scene entities and `VKE_SYNC` values follow for all players, also for late ones. `mine()`, `request()` and `onRequest()` make it clear who decides. The host takes everyone along to another scene.
- `VKE_TEST(Duel, players = 2)` runs one process per player in step. 20 runs without delay and 20 at 150 ms with 5% loss each gave one identical result. Three-player tests cover a late joiner and a player who disappears.
- Two packaged players still connect over real UDP, by address and by PIN on one computer.
- New template **Firefly Pond**: 2D, menu, 2 players, rematch, three tests.
- Moebius bug 3: an exception in a script stops only that script and is reported with script, entity and hook.
- Not tested: two physical computers, the rendezvous server with the new protocol version, more than three players.

### Phase 7 · Rendering and animation, merged at 11:00

Made by a subagent, reviewed and merged. All 31 tests pass. The portal template and Moebius look the same as before, apart from smoother edges.

- Base color and normal textures and several materials from `.glb` files.
- Shadows from the first sun and the four nearest spot lights, also through portals. They are off until a light has `"shadows": true`, so old scenes do not change. Three 3D templates turn them on.
- 4x anti-aliasing, transparent materials sorted by distance, particles in 3D.
- Out-of-view objects are skipped, copies are drawn together, and each object gets the 8 lights that matter most to it. 2000 meshes with shadows at 1920x1080 take 1.6 ms per frame on the RTX 5070 and 4.5 ms on the Radeon 780M. The goal was 16.7 ms.
- Animation clips blend. A scene can hold a table of states such as idle, run and jump.
- No Vulkan validation messages in the rendering tests, the portal template and a complete automatic run of Moebius.
- Not included: shadows from point lights, metal, roughness and glow maps, turning single bones. Old custom shaders cast shadows but do not receive them.

### Phase 6 · Games made by agents

Fresh agents make games from one-page descriptions with nothing but a new project and the `vke` tool. They note every gap in the game's `ENGINE_REQUESTS.md`. Gaps in the documentation get fixed, wishes for features stay there for the owner to decide.

- Lantern Moth (2D) and Snow Fort (2 to 4 players): in progress.
- Fixed so far: a complete post-process example, how scripts and playtests share values, `session()` in playtests.
