Scenes, entities and changing them safely.

A scene is `scenes/*.scene`, JSON with `version` 2 and a list of `entities`. Fields left out have their default value. `vke schema` lists every component and field, `vke schema sprite` one of them.

```json
{"id": "000000000000a102", "name": "Player", "parent": "000000000000a101",
 "transform": {"position": [0, 1, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1]},
 "sprite": {"color": [1, 0.5, 0.1, 1], "layer": 2},
 "collider": {"shape": "box", "size": [1, 1, 1]}, "rigidBody": {},
 "scripts": [{"type": "Player", "props": {"speed": 5}}]}
```

- `id` is 16 hex digits, unique in the file, and never changes. Leave it out with `create` to get a new one.
- `parent` holds the id of another entity. `transform` is relative to the parent.
- `"active": false` switches an entity off with everything below it, until a script switches it on. See the topic pause.
- A reference to an entity is `{"entity": "000000000000a102"}`.
- Y is up, forward is -Z, angles are degrees. 2D scenes use X and Y, `layer` decides what is in front.
- The first camera with `"primary": true` is the one shown. In 2D `orthoSize` is half the height of the view.
- Paths are relative to the project: `"texture": "assets/coin.png"`, `"mesh": "model:assets/ship.glb"` or `"primitive:cube"`, `sphere`, `plane`.

## Reading

```sh
vke scene list                          # outline: names, ids, components, positions
vke scene get Player Door --json        # complete entities, by name or id
vke scene list --scene scenes/level2.scene
```

## Editing

One call applies all changes or none, checks the result and refuses locked entities.

```sh
vke scene edit '[
  {"create": {"name": "Coin", "transform": {"position": [3, 1, 0]}, "sprite": {}}},
  {"entity": "Player", "patch": {"rigidBody": {"mass": 2}, "sprite": null}},
  {"entities": ["Lamp A", "Lamp B"], "path": "/light/intensity", "value": 3},
  {"entity": "Old wall", "delete": true}
]'
vke scene edit --file changes.json --scene scenes/level2.scene
```

`patch` merges objects and removes what is `null`. `path` sets one value, also in lists: `/scripts/0/props/speed`. Deleting an entity deletes its children.

Editing the file directly is fine too. Run `vke check` afterwards. An open editor merges your changes with the person's unsaved ones and keeps theirs where both changed the same field.
