Files of a project, its settings, and packaging.

| Path | Content |
| --- | --- |
| `project.json` | Name, dimension, main scene, gravity, window, input actions, shaders |
| `GAME.md`, `art/STYLE.md` | What the game is, and how it looks |
| `scenes/`, `prefabs/` | JSON, see the topics scenes and prefabs |
| `scripts/`, `shaders/` | C++ and GLSL, compiled by `vke build` |
| `tests/` | Playtests, see the topic playtests |
| `assets/`, `art/source/` | Files the game uses, and untouched originals |
| `ENGINE_REQUESTS.md` | What the engine lacks |
| `.vke/`, `build/` | Generated. Never edit or commit them |

```json
{"name": "Night Post", "dimension": "2D", "mainScene": "scenes/main.scene",
 "gravity": [0, -20, 0], "window": {"width": 1280, "height": 720, "fullscreen": false}}
```

`vke new DIR --2d` creates an Empty 2D project with `"dimension": "2D"` and one orthographic camera. This is shorthand for `vke new DIR --template empty2d`. Choose one option. Use `--template empty` for a 3D camera and a sun. Without either option you get Pickup Game.

`vke package` builds a folder and an archive for Linux in `build/`. It contains the player, libraries and the project without sources, tests and `art/`. It runs on distributions at least as new as this computer's.
