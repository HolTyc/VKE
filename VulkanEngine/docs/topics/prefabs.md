Reusable entities in `prefabs/*.prefab`.

A prefab file has the format of a scene with exactly one entity without a parent. Use one for everything that appears more than once or is spawned by a script.

An instance in a scene stores only what differs:

```json
{"id": "000000000000b001", "prefab": "prefabs/Coin.prefab",
 "overrides": {"000000000000c001": {"transform": {"position": [4, 2, 0]}}},
 "removed": ["000000000000c002"]}
```

Scripts are overridden by their position in the list, not as a list: `"scripts": {"0": {"props": {"speed": 4}}}`.

The keys of `overrides` are ids inside the prefab file. The first one here is the prefab's top entity, whose position is always kept in the scene. `vke scene edit` writes overrides for you: select the member by name or id.

```cpp
vke::Entity* coin = spawn("prefabs/Coin.prefab", {4, 2, 0});   // in a script
if (coin) coin->transform().rotation.z = 45;
```

- A change to the file reaches every instance, except for the fields an instance overrides.
- `"active": false` or `true` in `overrides` switches a member off or on in one instance.
- A prefab may contain instances of other prefabs, but not of itself.
- The entities of an instance cannot get another parent. Unpack the instance in the editor first.
