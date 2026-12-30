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
