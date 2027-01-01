# Inspect the spinning cube

Take a close-up at a repeatable point in the rotation.

```sh
vke shot --at 0.25 --from 2,1.8,4 --to 0,0.75,0 --fov 35 --out cube.png
```

To see the cube's surface data, add these two fields to `project.json` in a copy of this project.

```json
{
  "shaders": [{"name": "tagged", "vert": "shaders/instanced.vert", "frag": "shaders/tagged.frag"}],
  "postProcess": {"vert": "shaders/surface.vert", "frag": "shaders/surface.frag", "data": true}
}
```

Assign the material and give the cube an ID of 201. This example shader uses shininess for the ID.

```sh
vke scene edit '{"entity":"Spinning Cube","patch":{"meshRenderer":{"material":{"shader":"tagged","shininess":201}}}}'
vke shot --at 0.25 --from 2,1.8,4 --to 0,0.75,0 --fov 35 --out surface.png
```

Red shows the ID, green shows proximity and blue comes from the shaded picture. The ground has no tag. Toggle **View → Post-process** in the editor to compare. See `vke docs shaders` for the GLSL interface.

## Check distance and motion

The main camera uses reversed depth. The cube is on light layer 1 and the sun reaches layers 0 and 1. The ground culls its back face. The cube can hide other meshes while its material uses the basic shader.

In a fresh copy, try a detailed sphere near the camera and a cheaper cube at distance. Pause at one game time and translate the camera by 1 mm per frame across the switch.

```sh
vke scene edit '{"entity":"Spinning Cube","patch":{"meshRenderer":{"mesh":"primitive:sphere","lods":[{"distance":4,"mesh":"primitive:cube"}]}}}'
vke shot --from 0,0.75,3.995 --to 0,0.75,0 --frames 10 --step 0,0,.001 --out detail.png
```

Check `detail-0000.png` through `detail-0009.png`. For an actual model, choose a simpler mesh with a matching silhouette.

To try cylinder physics with the same project, add these two entities to the scene and watch the collider outlines with `vke shot --at 2 --debug`.

```json
{"name":"Floor collider","transform":{"position":[0,-0.5,0]},"collider":{"size":[12,1,12]}},
{"name":"Can","transform":{"position":[2,1,0]},"rigidBody":{"tumble":true},
 "collider":{"shape":"cylinder","height":0.8,"radius":0.35,"friction":0.5}}
```
