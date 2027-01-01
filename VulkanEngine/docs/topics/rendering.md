Models, lights, shadows, glass, particles and speed in 3D. Your own shaders: `vke docs shaders`.

Fields of `scenes/*.scene`. `vke schema meshRenderer` (or `light`, `particles`)
lists them all. Check the result with `vke shot`, or `--view all`.

## Models and materials

```json
{ "id": "b1", "name": "Barrel", "transform": { "position": [2, 0, -3] },
  "meshRenderer": { "mesh": "model:assets/barrel.glb", "material": { "shader": "basic" } } }
```

- A `.glb` brings its own base color and normal textures and any number of
  materials. Keep `albedo` white to see them as they are; other values tint them.
- `material.texture` replaces the textures of the whole model.
- Alpha modes of the file work: MASK cuts holes (also into shadows), BLEND is
  see-through. Metal, roughness, glow and occlusion are ignored. `shininess`
  (1 to 256) and `specular` (0 to 1) set the highlight.
- PNG and JPEG only, no KTX or WebP. Textures always repeat.
- The shader `tiled` lays textures out in world space, for stretched walls.
  `uvScale` is then repeats per unit.

## Large scenes

- Use `material.cullBackFaces` on closed, consistently wound meshes. By default both sides draw.
- Set `meshRenderer.lods` to e.g. `[{"distance":20,"mesh":"model:assets/simple.glb"},{"distance":100,"mesh":"primitive:cube"}]`. Use increasing positive distances from the main camera to the entity origin. Shadows and portals share that selection. Colliders keep the original mesh.
- Mark large opaque `primitive:cube` walls with `meshRenderer.occluder`. Use the basic shader without textures or culling, visible everywhere. The main view skips bounded objects entirely behind one face. At most 24 faces are tested. Partial coverage and unbounded custom shaders still draw.
- For long views set `camera.reversedDepth` to true. The main view uses near 1 and far 0 with floating point depth where available. Update depth-reading filters too.
- Set `lightLayer` on a meshRenderer or skinnedMesh (0–15, default 0). A light's `layerMask` selects receivers and shadow casters. For layers 0 and 2 use 5. The default 65535 reaches all layers.

## Light and shadows

```json
{ "id": "a1", "name": "Sun", "transform": { "rotation": [-50, 30, 0] },
  "light": { "type": "directional", "intensity": 1, "shadows": true } }
```

- Shadows are **off** unless a light has `"shadows": true`. They work for the
  first such directional light and for the four nearest such spot lights. Point
  lights cast none.
- Lights shine along the entity's -Z: pitch -90 is straight down.
- An indoor level with a sun needs `"castShadows": false` on its ceiling, or
  everything inside is dark. The same goes for sky domes.
- The gun of a first-person view (`"visibility": "mainView"`) casts no shadow.
  The player's body (`"portalViews"`) does.
- A point or spot light has `intensity` at its position and fades to nothing at `range`: half way 56% of it is left,
  at 80% of the way 13%. There is no inverse square, so a large `range` lights a whole room evenly.
- Any number of lights may exist, and each object is lit by the 8 that matter
  most to it. Split a floor under more than 8 lamps into several pieces.
- Ambient light is set from scripts that include `<vke/Renderer3D.hpp>`:
  `renderer().ambientLight = {.2f, .2f, .25f};`

## Transparency and particles

```json
"material": { "albedo": [0.4, 0.8, 1, 0.35], "transparent": true }
```

Alpha counts only with `"transparent": true`. Such objects are drawn from far
to near by their centers, so split long glass walls that cross each other. They
cast no shadow. `particles` are soft dots that face the camera, in world space.
They are emitted while the game plays, and `layer` matters in 2D only.

## Speed

What is out of view is skipped. Copies of a mesh that differ only in pose and
tint are drawn together, so build levels from repeated pieces. `renderer().stats()`
has the `objects`, `draws` and `triangles` of the last frame.

```sh
vke bench --scene scenes/level1.scene --at 5      # 300 frames from there, at 1920x1080, without a window
vke bench --input run.json --at 8 --frames 600 --width 1280 --height 720
```

It plays on and draws every frame, but writes no pictures. `update` is the time of scripts and physics, `draw` that of the processor for
drawing, and `gpu` that of the graphics card. `frame` is the slower of the two processors, since they work at the same
time. Look at `p99` as well as the median, and compare only numbers from the same `device`. 60 fps are 16.7 ms.
