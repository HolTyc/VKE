# Engine requests

What VKE lacked while Moebius was made, on 2026-12-29. Nothing here has been
changed in the engine: the owner decides. Sizes are estimates for the work:
**S** under a day, **M** days, **L** a week or more.

Sources: making this game, a second game made only from the documentation
("Gem Room", 7 prefabs, a patrolling enemy, an animated character), and a check
of every claim against the source.

## Verdict

**VKE is usable for small 3D games today.** Both games could be finished,
packaged and won by a script without touching the engine. Nothing blocked the
work completely.

What it costs: characters need a lot of code, everything looks flat without
extra shaders, and a few bugs break obvious ways of doing things. If only five
things are done, take these:

1. Bugs 1 to 4 below. Small, and every game will hit some of them.
2. Animation blending, with a way to turn single bones (A1).
3. Sun shadows (R1).
4. Several materials per model, with real textures from `.glb` files (R2).
5. Ground information and collision layers (P1, P2).

## Bugs

"Seen" means reproduced by running it, "read" means found in the source.

| # | Bug | Status | Way around it | Size |
| --- | --- | --- | --- | --- |
| 1 | A position written in `onTriggerEnter`, `onCollisionEnter` or `onTeleport` is lost: `Physics::interpolate` overwrites it. The documentation says writing a position teleports. Falling into slime did nothing. | Seen in both games | Set a flag and move in the next `onFixedUpdate` | S |
| 2 | Leaving `Input::source` set by a script crashes on exit, because the script library is unloaded first. | Seen | Clear it in `onDestroy` | S |
| 3 | An exception in a script ends the editor. A packaged game then says it "needs a graphics driver with Vulkan support". | Seen in a package | Catch everything in scripts | S |
| 4 | Destroying your own entity in a collision callback frees the script while it still runs. In `onUpdate` it is delayed as it should be. | Read | Make it the last line of the callback | S |
| 5 | Packaged games show `?` for letters such as ř, ě, č and ž. The editor shows them. | Seen | None | S |
| 6 | A project whose shader file is missing closes the editor on opening. | Seen | Fix `project.json` by hand | S |
| 7 | `raycast` still hits entities that were destroyed a moment ago in the same step. | Seen | Remember what was destroyed | S |
| 8 | Packaging into another folder also packs the project's own `build/`. | Seen | Delete `build/` first | S |
| 9 | Images inside `.glb` files come out too bright (no sRGB decoding). | Read | Put the image on the material instead | S |
| 10 | Animation keys of type STEP are blended instead of jumping. | Read | Use dense linear keys | S |
| 11 | Stop does not restore ambient light and clear color that a script changed. | Read | Set them on every start | S |

## Rendering

| # | Needed | What this game does instead | Proposal | Size |
| --- | --- | --- | --- | --- |
| R1 | **Shadows.** Without them nobody can tell how high the robot is. | A disc below him, placed by a raycast and dithered in `shadow.frag` | One shadow map for the first directional light, shared by portal views | M to L |
| R2 | **Several materials per model, and textures from `.glb`.** One material covers the whole file, and its images are reduced to one color per vertex. | Glowing parts are files of their own: the gun is 3 models, the robot 16 | Submeshes with a material list, matched by the names in the `.glb` | M |
| R3 | **Better lights.** Only the first eight in the scene count, even if they are off or far away. | `LampPool` moves three lights to the nearest lamps | Skip dark ones and rank the rest by distance, for each portal view. Later, choose per object | S, then M |
| R4 | **Normal, roughness, metal and glow maps** | Painted plastic only, with contact shading baked into vertices in Blender | More optional textures in `Material`, with neutral defaults | M to L |
| R5 | **Transparent materials.** No glass, holograms or soft shadows. | Left out, or dithered | A blend mode in `Material`. The pipeline option already exists | M |
| R6 | **Particles** for landings, shots, slime | Left out | A `ParticleComponent`. Needs R5 | M |
| R7 | **Values for custom shaders.** There is no time, and only `shininess`, `specular` and `uvScale` can be passed. | The strip's phase travels as "shininess" and its energy as "specular" | Time in the unused `params.w`, and one free `vec4` per material | S |
| R8 | **Compile project shaders,** and reload them when they change | `shaders/build.sh`, then reopen the project | Treat `.vert` and `.frag` like scripts | S to M |
| R9 | **Ambient light, background and fog in the scene** | Set by `Player.cpp`, so the editor shows different light than the game | An `environment` block in the scene file and Inspector | S |
| R10 | **Smoother edges.** Thin pipes and portal rims look jagged. | Nothing | Anisotropic filtering and FXAA first, then MSAA | S, then M |
| R11 | **Skip what is out of view.** Everything is drawn again for every portal view. | Not needed yet at this size | Test bounds against each view | S |

## Animation

| # | Needed | What this game does instead | Proposal | Size |
| --- | --- | --- | --- | --- |
| A1 | **Blend clips, and turn single bones** to aim or look | `Robot.cpp` samples two clips by hand, mixes them, turns head and arms, and moves 16 rigid meshes. It works only because he is a robot; soft characters cannot do this. | `play(clip, fade)`, and a pose that scripts can change before it is drawn | M |
| A2 | **`visibility` for animated models.** Static ones have it. | One more reason for rigid parts | The same field on `SkinnedMeshRendererComponent` | S |
| A3 | **Attach things to bones** | `Robot.cpp` places the gun in the hand | A `BoneAttachmentComponent` | S |
| A4 | **Animation without a skeleton,** and hiding parts of a model | A tiny invisible triangle in `rig.glb` makes it loadable | Treat animated nodes as bones. Add a list of hidden nodes | M |
| A5 | **Animation events** | Footsteps are counted by distance | `onAnimationEvent(name)` | M |

## Physics

| # | Needed | What this game does instead | Proposal | Size |
| --- | --- | --- | --- | --- |
| P1 | **What am I standing on?** Only `grounded` exists, and platforms leave players without friction behind. | A ray downwards, then the platform's speed is added by hand | `ground`, `groundNormal` and `groundVelocity` in `RigidBodyComponent` | S |
| P2 | **Collision layers, and filters for rays** | Rays are cast again behind loose things | `layer` and `mask` on colliders, a filter for `raycast` | S to M |
| P3 | **Climb small steps.** Bodies stop at any edge, however low. | The stage has no collider, so that he can walk on it | A `stepHeight` for bodies | M |
| P4 | **Capsules, cylinders and level meshes** | Boxes for everything, also for the round pad | Capsule first, static meshes later | M, then L |

## Scripts, sound and input

| # | Needed | What this game does instead | Proposal | Size |
| --- | --- | --- | --- | --- |
| S1 | **Reach the script of another entity** | A global in `Game.hpp` | `entity.getScript<Player>()` | S |
| S2 | **Switch entities off.** Hiding means scale 0, which leaves colliders and lights on. | Scale 0 | An `active` flag, inherited by children | M |
| S3 | **Load or restart a scene** | One scene with all rooms in a row | `loadScene(path)`, done at the end of the frame | S to M |
| S4 | **Pause and quit** | Left out: there is no pause menu | Pause and time scale in `GameRuntime`, and `quit()` that only stops Play in the editor | S |
| S5 | **Text and simple UI.** Lines in a block are not centered, sizes do not follow the window, and there are no images. | `Hint` draws each line by itself | Center lines, relative sizes, `drawImage` and `drawRect` | S |
| S6 | **Mouse movement and wheel as input actions** | `mousePosition()`. A simulated player cannot use it and turns the view directly. | `MouseX`, `MouseY`, `WheelUp`, `WheelDown` | S |
| S7 | **Sounds with a position** for one-off effects | They play everywhere at the same volume | `playAt(clip, position)` | S |

## Tools and documentation

| # | Needed | What this game does instead | Proposal | Size |
| --- | --- | --- | --- | --- |
| T1 | **Playtests at a fixed time step, faster than real time.** One run takes 50 seconds. | `Autoplay.cpp` plays in real time | `vke-player --playtest`, using the existing `Application::step(dt)` | S |
| T2 | **Tell me about mistakes in scene files.** A wrong key, script, clip or shape name is ignored without a word. | Look at the picture and wonder | `vke-editor --check <project>` with an exit code, also before packaging | M |
| T3 | **Leave files out of the package.** `art/` with its Blender files is shipped. | Accepted: 1 MB | A list in `project.json`, with `art/` and shader sources left out by default | S |
| T4 | **Reload changed models and images.** Even reopening the project keeps the old ones. | Restart the editor | Compare file times | M |
| T5 | **A description of the scene format.** Both games had to read the serializer. | `art/build_level.py` generates the scene | `docs/SceneFormat.md`, and a 3D template with an animated character | S |
| T6 | **Messages from scripts in the Console,** and lines for debugging | `fprintf` | `log()` and `drawLine()` | S |

## Keep as it is

- **Blender works without any setup.** A script builds 39 models and 8 clips in
  under 3 seconds, and all of them loaded on the first try.
- **Custom shaders** run everywhere, also inside portal views. The strip is
  shaped entirely in its vertex shader.
- **Portals** can be combined with anything: carried things, an outside camera
  that follows through them, shadows, the robot's animation.
- **The script API.** Few functions, compile errors with file and line, results
  in seconds. Shared headers in `scripts/` work.
- **Testing without a window.** Both games prove that they can be won.
- **Packaging** is one command and worked on the first try.
- **Speed.** The editor shows the whole level at about 1 ms per frame.
