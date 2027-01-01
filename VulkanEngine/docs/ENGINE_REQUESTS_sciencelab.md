# Engine requests

For each gap record the need, workaround and proposed engine change.

## Depth, normals or a second picture for the screen filter (from the ink shaders)

- **Need:** outlines around things. A filter needs depth, normals and an id per face for that, but `postProcess` gets only the color picture.
- **Workaround:** the ink shaders hide an id in the alpha channel and 5 bits of data each in green and blue (`shaders/ink.glsl`, `pack()`). It works, but multisampling averages the ids at edges, transparent materials and particles overwrite them, and there is no room for depth.
- **Proposal:** an optional second output for material shaders (`layout(location = 1) out vec4 outData`), not averaged, and the depth, both as further bindings of the filter.

## The screen filter in the editor's scene view

- **Need:** a game whose look is made in the filter looks unfinished while its levels are built.
- **Workaround:** the ink shaders draw everything but the outlines without it.
- **Proposal:** a switch in the scene view that applies `postProcess`.

## Drawing near things first (from the showcase)

- **Need:** the ink shader is expensive for every pixel, and what is drawn first and covered later is paid for twice. `scenes/showcase.scene` took 16.4 ms with the hall first in the file and 15.0 ms with the engine first and the walls last.
- **Workaround:** the order of the entities in the scene file: engine and enemies, pillars, floor, walls.
- **Proposal:** sort opaque objects from near to far, or draw the depth alone first.

## A free camera for `vke shot`

- **Need:** look at one spot of a big model from a chosen place. `--entity` and `--view` always show the whole thing.
- **Workaround:** a temporary copy of the scene without the player and with a camera entity.
- **Proposal:** `vke shot --from x,y,z --to x,y,z [--fov N]`.

## Bodies that tumble

- **Need:** ScienceLab is built around physics. Thrown cups, crates and barrels should tip over, roll and lie on their side.
- **Workaround:** bodies fall, slide and bounce upright. Carried things turn only about Y, by script.
- **Proposal:** angular velocity, inertia from the collider and friction that turns bodies, as an option of `rigidBody` (for example `"tumble": true`), so that existing games stay as they are.

## A script or component added to one prefab instance

- **Need:** the same model with a script in one scene and without it in another.
- **Workaround:** the scripts are part of the prefab.
- **Proposal:** say in `vke docs prefabs` whether `overrides` can add a script beyond the end of the list, and allow it if not.
