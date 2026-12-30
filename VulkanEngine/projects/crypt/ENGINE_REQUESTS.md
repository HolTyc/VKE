# Engine requests

For each gap record the need, workaround and proposed engine change.

Written while making Candle Crypt (first-person, 3D) from the documentation alone. Newest entries last.

## 1. `vke check` rejects the shader path from the documentation

- **Needed:** `"vert": "shaders/instanced.vert"` with a fragment shader of my own, as in `vke docs shaders`.
- **Happened:** `vke check` says `error ... Cannot find shaders/instanced.vert`. `vke build` and `vke shot` find the
  engine's file and the shader works, so only the check is wrong. Its advice (".spv file") led to the workaround.
- **Workaround:** `"vert": "shaders/instanced.vert.spv"` passes everywhere.
- **Proposal:** Let the check search the engine's assets for sources like the loader does, or document the `.spv` path.

## 2. A shader of my own cannot be used on a `skinnedMesh`

- **Needed:** The skeletons should get the same mist and bumps as the walls.
- **Happened:** The docs only describe shaders for `meshRenderer`. By guessing I registered one with
  `"vert": "shaders/skinned.vert.spv"`. The game accepts it without a warning, but `vke check` says
  `Unknown shader 'bones' Use skinned or register the shader`, although it is registered in `project.json`.
- **Workaround:** The skeletons use the built-in `skinned` shader, so they do not fade into the mist.
- **Proposal:** Allow registered shaders on `skinnedMesh` in the check, and name the vertex shader for it in the docs.

## 3. No documented way to quit the game

- **Needed:** A "Quit" button. `Escape` closes a packaged game "unless an action uses it", and a first-person game
  needs Escape for its pause menu, so a script has to be able to quit.
- **Happened:** `vke docs api` lists `app()` but none of its functions, and no header for it. I tried names until
  one compiled: `app().close()` with `#include <vke/Application.hpp>`.
- **Proposal:** Document `app().close()`, or add `quit()` to `Script`. List the functions of `app()` and `window()`.

## 4. `ui` of kind `text` ignores `background`

- **Needed:** Subtitles on a dark panel, a full-screen fade, and a dimmed backdrop for the pause menu.
- **Happened:** The schema has `background` ("Background RGBA") for every widget, without a warning from `vke check`,
  but a text draws none. My fade did nothing, and I only noticed in the pictures of a playtest.
- **Workaround:** Subtitles are buttons with `"enabled": false`, the fade is a full `bar`.
- **Proposal:** Draw the background of texts if its alpha is above 0 (default 0 for texts), or say in the schema which
  kinds use it. A kind `panel` and a documented way to fade the screen would help every game.

## 5. `vke level` cannot be told about gates and lifts

- **Needed:** A level that passes the check. All three levels end behind something a script opens or moves.
- **Happened:** `Way out  The player cannot reach the trigger` with exit code 1 for each level, although a playtest
  finishes them. The finding is right for the file, but it hides real mistakes and cannot be silenced.
- **Workaround:** I read the list by hand and rely on playtests.
- **Proposal:** Count a collider as passable, or a kinematic body as a lift between two places, when the entity says so,
  for example `vke level --open Gate --lift Barge:0,0,-8.9`, or a field that marks a finding as expected.

## 6. `expect(ok, text)` tells the past

- **Happened:** `expect(walk(), "..." + where())` printed positions from before the walk, since C++ does not fix the
  order of arguments. I chased a wrong place for a while.
- **Workaround:** A helper that takes the result first and builds the text afterwards.
- **Proposal:** An overload with a lambda for the text, and a line about it in `vke docs playtests`.

## 7. Speed cannot be measured without a window

- **Needed:** To prove "60 fps at 1920x1080" as an agent that must not open windows.
- **Happened:** `vke play` draws nothing, so `renderer().stats()` is always 0 there. In a test it has values only after
  a `shot()`, and a shot takes about 400 ms even for an empty scene, so timing it says nothing.
- **Workaround:** None. I only have counts: at most 492 objects in 178 draws.
- **Proposal:** `vke bench --scene FILE --at 5 --width 1920 --height 1080`, which draws some hundred frames off-screen
  and reports CPU and GPU milliseconds, objects, draws and triangles.

## 8. The mouse cannot be played in a test

- **Needed:** A test that looks around with the mouse, which is what most people will use.
- **Happened:** `hold` and `press` take actions and buttons only. The docs do not say either whether `mousePosition()`
  keeps counting while the cursor is captured, whether y grows downwards, or that the first values after capturing jump.
- **Workaround:** The bot turns with the right stick. The mouse path is untested. I skip the first frames after capturing.
- **Proposal:** `moveMouse(dx, dy)` in tests and in `run.json`, and `mouseDelta()` for scripts.

## 9. `--view` pictures are drowned by distance fog and by a sky

- **Happened:** The camera of `--view top` seems to stand far away, so a shader that computes mist from `ubo.camPos`
  covers the level, and a sky dome shrinks the level to 40 pixels.
- **Workaround:** `--cut` and guessing from the outline.
- **Proposal:** A flag in `ubo` for editor views, `--fit NAME` or `--region x0,z0,x1,z1`, and leave out meshes with
  `castShadows: false` when framing.

## 10. Small questions the documentation did not answer

I found these out by trying, or still assume them:

- Can `hold(action, value)` be called again every step to change the value? (Yes.)
- Does `session()` keep its values when `load()` is called twice in one test? (Not tried on purpose.)
- Are back faces drawn? I built the sky dome with its faces turned inwards to be safe.
- `push.params` can carry values of my own to a shader, but it has no time. The water needs a script that writes the
  seconds into `uvScale`. **Proposal:** put the time into `ubo`.
- How bright is `intensity: 1` at which distance, and how does `range` fade? I needed several rounds of pictures.
- Does a trigger event come when a kinematic body carries the player into it? (Not needed in the end.)

## What worked well

Static colliders as navigation, `character` with moving platforms, `setState`, repeatable tests with pictures of failures,
and error messages of `vke build` were right the first time. The three chases over stairs needed no tuning of paths.

## 11. `vke task end` prints everything it touched

- **Happened:** 159 KB of JSON for three generated levels, one record per entity. That fills an agent's memory.
- **Proposal:** Print counts per file, and the list only with `--json`. The same goes for `vke shot --json` (all entities
  and one `spawn` event each).
