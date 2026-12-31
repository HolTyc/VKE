Several scenes, menus, restarts, and values that survive a change.

```cpp
loadScene("scenes/level2.scene");          // after the current frame. False if the file is missing
session().set("coins", 3);                 // int, float, bool, glm::vec3 or std::string
int coins = session().get("coins", 0);     // the second value is used when nothing is stored
session().clear();                         // a new game
```

- The new scene starts from its file. Everything else from the old one is gone, including pointers and ids.
- Music goes on if both scenes have a source with the same clip and `"persistent": true`. See the topic audio.
- Restart a level by loading it again.
- `get` converts between numbers and bools. For a string or vector ask for the same type, or you get the second value and a warning.
- `mainScene` in `project.json` is the first scene, usually the title.
- An invalid scene keeps the running one and logs a warning.
- `session()` lasts until the game ends. Write a file yourself for anything that should last longer.

A common structure is `main.scene` (title), `level1.scene` to `level3.scene` and `end.scene`, with the player and shared UI as prefabs.
