# Engine requests

For each gap record the need, workaround and proposed engine change. Newest at the end.
Severity: **wrong** (docs or engine), **missing**, **surprise**, **nice**.

## 1. `vke docs physics` is announced but does not exist (wrong)
- Need: how sphere colliders slide along tiles, whether triggers report a body that is already inside, what `physics()` can do.
- Happened: the table in `vke docs scripts` says "`physics()` ... See the topics input, audio, physics, multiplayer". `vke docs physics` answers "Unknown topic physics".
- Workaround: small experiments.
- Proposal: write the topic (body types, triggers, overlap and ray queries with signatures), and test that every topic named in a document exists.

## 2. No documented way to read a value of another script (missing)
- Need: the HUD wants the moth's glow, the gate wants to know which lanterns burn, tests want both.
- Happened: `entity().get<MyScript>()` looks right after reading `get<vke::SpriteComponent>()`, but fails inside Entity.hpp with "invalid static_cast from Component* to MyScript*". No topic says how scripts talk to each other or how a test reads a script's value.
- Workaround: see the entry on shared state below.
- Proposal: `entity().script<MyScript>()` (or let `get` find scripts), one example in `vke docs scripts` and one in `playtests`.

## 3. Post-process shader: the interface is not written down (missing)
- Need: a bloom and vignette for the whole picture.
- Happened: `vke docs shaders` says "start from the engine's assets/shaders/basic.vert", but a game project does not contain that file and is not allowed to open the engine. For the post-process shader neither the vertex interface nor the place of `strength` and `params` (push constant? uniform?) is given.
- Workaround: a full screen triangle from `gl_VertexIndex` and a shader without parameters worked at the first try. `strength` and `params` are unused in this game, because I could not know how to read them.
- Proposal: print a complete minimal `screen.vert` and `screen.frag` in the topic, and let `vke docs shaders --example` write them into `shaders/`. Say that the UI is drawn after the filter (it is, which is good) and whether a script can change `params`.

## 4. No lights in 2D (missing)
- Need: lanterns that light a dark garden with shadows from hedges. This is the heart of the game.
- Happened: `light` is described as "Illuminates surfaces in a 3D scene"; nothing says what a 2D game should do.
- Workaround: the art script bakes one lit picture with shadows for each lantern, which fades in over the dark garden. It looks good, but it is static: when a hedge or a lantern moves, `python3 art/make_art.py` has to run again, and the moth itself cannot light the hedges.
- Proposal: a 2D `light` (color, radius) that multiplies sprites, plus a scene-wide ambient color and shadows from tilemaps. As a smaller step: additive and multiply blending for `sprite` and `particles`.

## 5. Tiles have only a flat color (missing)
- Need: hedges with leaves.
- Workaround: the tilemap has alpha 0 and only collides. The picture is baked from the same rows.
- Proposal: `texture`, `columns`, `rows` and `frame` in the legend, with optional automatic borders.

## 6. C++ names and types of components are not documented (missing, cost the most guesses)
- Need: `emitting` of `particles`, `value` of a UI bar, `trigger` of a collider from a script.
- Happened: `vke schema particles` names the JSON fields only. The class is `vke::ParticleEmitterComponent`, not `ParticlesComponent`. I found it because the compiler suggested it. The same for `SpriteAnimationComponent` (`animation`), `RigidBodyComponent`, `AudioSourceComponent` (`audio`), `UIComponent` (`ui`), and for `id()`, which is a `uint32_t` while files hold 16 hex digits.
- Workaround: compile wrong code on purpose and read the suggestions.
- Proposal: `vke schema` prints the C++ class per component and the C++ type per field where it differs from the JSON type. A list "all members of Script, Entity, Scene" in `vke docs scripts`.

## 7. A script cannot change the picture of a sprite or a UI image (missing)
- Need: the digits of the total time, drawn in the lettering of the game.
- Happened: `texture` is a string in the scene, but a `std::shared_ptr<vke::Texture>` in C++. No topic says how to load one.
- Workaround: digits are sprites in the world with a sheet and one clip per digit.
- Proposal: document it, for example `sprite->texture = loadTexture("assets/x.png")`. Also: a font file per UI text would have made the pictures unnecessary.

## 8. Overriding one script property of a prefab instance (missing in the docs, misleading error)
- Need: each bat has its own route.
- Happened: I repeated the `scripts` list in `overrides`, as in a normal entity. `vke check` then says "No entity has id 000000000000c002", because ids inside the prefab are not valid there. The real form is `"scripts": {"0": {"props": {"to": [..]}}}`, an object with the position as key.
- Workaround: let `vke scene edit` with `"path": "/scripts/0/props/to"` write it, then read the file.
- Proposal: show this form in `vke docs prefabs`, and let the check say "a list is not allowed here, use {\"0\": ...}".

## 9. `vke scene edit` refuses to work while any script has a compile error (surprise)
- Happened: a data-only change to a scene was rejected with 40 lines of compiler output, and nothing said that the edit had not been made.
- Proposal: use the last known script schema and warn, or end with one line "nothing was changed".

## 10. Tests: keys, gamepad buttons and session values (missing in the docs)
- Need: prove that the menu works with keyboard and gamepad.
- Happened: `vke docs playtests` says `press` and `hold` take an action. UI buttons are not actions. I guessed `press("Enter")` and `press("PadA")`, and both work, which is excellent. `session()` does not exist in a test, so a stored score or time cannot be read there.
- Workaround: read what the session shows on screen (value of the glow bar, clips of the digits).
- Proposal: document that every binding name works in `press`, `hold` and in the JSON of `vke play`, and offer `session()`.

## 11. Helper functions of playtests (missing in the docs)
- Need: one helper that steers the moth, shared by several tests.
- Happened: `entity`, `hold`, `run` ... are members of a class, so a normal function cannot call them ("'hold' was not declared in this scope"). The name of the class is not documented.
- Workaround: found `vke::Test` with a deliberate compile error; helpers take `vke::Test& t`.
- Proposal: one sentence and an example `void walk(vke::Test& t) { t.hold("move_x", 1); }`.

## 12. `vke play` drops events that are not sorted by time (wrong)
- Happened: with shots at 0.5, 1.5 and 1.0 in this order, the one at 1.0 is never taken, the run ends at 1.5 s although `duration` is 2, and there is no warning. In a longer run a `release` listed late looked like a bug in my game.
- Workaround: sort the list.
- Proposal: sort it when loading.

## 13. Pictures are always 960×540 and `--entity` does not come close (nice)
- Need: judge a sprite of 60 pixels and the look at 1920×1080.
- Happened: `vke shot --entity "Lantern 0"` framed 34 units, more than the normal camera, probably because the invisible part of the light is 14 units wide.
- Workaround: composed the pictures in Python.
- Proposal: `--size 1920x1080` and `--radius 3`.

## 14. Nothing survives a change of scene except values (missing)
- Need: music that goes on while a garden restarts.
- Happened: every `loadScene` starts the music from the beginning. After each failed attempt it is heard again.
- Workaround: the music is a quiet loop with a soft beginning.
- Proposal: `"persistent": true` on an audio source (the same clip continues), or `audio().music(file)`.

## 15. No documented way to quit from a script (missing)
- Need: a Quit button on the title.
- Workaround: none; Escape closes the packaged game, so the game leaves Escape alone and uses M and Start for the title.
- Proposal: `quit()` in Script.

## 16. `vke test NAME` needs the complete name (nice)
- Happened: `vke test Finish` with three tests that begin like this answers "No test named Finish".
- Proposal: accept a part of the name, and list the names when nothing fits.

## 17. Output that is far too long for an agent (surprise)
- Happened: `vke schema` without a name prints about 1000 lines of JSON, and `vke task end` lists every touched entity and file, about 750 lines here, both without `--json`. Prefab instances appear in it with their id as name.
- Proposal: one line per component and "91 files, 100 entities" by default; the lists only with `--json`.

## 18. Starting the packaged game without a screen (missing)
- Need: prove that the archive starts, on a shared machine without opening a window there.
- Workaround: checked the files and libraries of the package only.
- Proposal: `vke package --verify`, which starts the result hidden for a second.

## What worked well
`vke check` with file, line and suggestion; `vke test` with pictures of a failure and positions; the speed of tests (105 s of play in a few seconds); solid tilemaps without seams; prefab references that are mapped to each instance; the post-process filter in 2D; UI buttons with gamepad focus without any code.
