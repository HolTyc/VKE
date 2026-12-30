# Candle Crypt

A game made with VKE. You work on the files in this folder. A person may have the same project open in the editor, sees your changes at once and can undo them.

Read `GAME.md` (what the game is) and `art/STYLE.md` (how it looks) first.

## How to work

1. `vke status` shows what the person selected, their notes, and locked entities.
2. `vke task begin "Short title"` groups your changes, so that the person can undo them together.
3. Change files, or use `vke scene edit` for scenes.
4. `vke check` finds every wrong field, reference, script name and compile error. Fix all of them.
5. `vke test` plays the game. Add or extend a test in `tests/` for what you changed.
6. `vke shot` writes a picture. Look at it when anything visible changed.
7. `vke task end`, then tell the person what changed and what they should try themselves.

If `vke` is not found, call it as `../../../build/vke`. Run it in this folder. A relative path starts at the project itself, so in a copy from `vke task begin --copy` put `../../../` in front of it.

Add `--json` to any command for complete results. Exit codes: 0 fine, 1 a problem in the project, 2 wrong usage, 3 the game crashed or hung.

## Commands

| Command | Result |
| --- | --- |
| `vke docs [topic]` | One short topic: animation, api, art, audio, input, levels, multiplayer, navigation, physics, playtests, portals, prefabs, project, rendering, scenes, scripts, senses, shaders, sprites, tasks, ui |
| `vke schema [component or script]` | Fields with type, default, range and description |
| `vke scene list`, `get NAME...`, `edit JSON` | Outline, whole entities, several changes at once |
| `vke play --input run.json` | Events, final state and warnings of a scripted run |
| `vke shot [--at 2] [--entity NAME] [--debug]` | A picture, optionally after some seconds of play |
| `vke test [NAME]` | Playtests |
| `vke task begin\|end\|list\|undo` | Groups of changes |
| `vke package` | The finished game for Linux |

Read the topic before you use a feature for the first time. You know Unity and Godot, and VKE differs.

## The essentials

- Scenes are JSON in `scenes/`, scripts are C++ in `scripts/`. There is no other scripting language.
- Y is up, forward is -Z, angles are degrees. 2D uses X and Y.
- Move things with a `rigidBody` and a velocity in `onFixedUpdate`. Draw and animate in `onUpdate`.
- Something solid needs a `collider`, something that moves also a `rigidBody`. A `trigger` only reports.
- Ids in scenes are permanent. Never change them and never use one twice.
- Things that appear more than once are prefabs.
- Every level is a scene of its own.

```cpp
#include <vke/Script.hpp>

class Spinner : public vke::Script {
public:
    float speed = 90;
    void onUpdate(float dt) override { transform().rotation.z += speed * dt; }
    VKE_SCRIPT(Spinner, VKE_PROPERTY(speed))
};
```

```sh
vke scene edit '[{"entity": "Star", "patch": {"scripts": [{"type": "Spinner", "props": {"speed": 45}}]}}]'
```

## Rules

- Change files only inside this project. Never change the engine. If it lacks something, add an entry to `ENGINE_REQUESTS.md`: what you needed, your workaround and a proposal.
- Leave locked entities and `art/source/` alone.
- Do not edit `.vke/` or `build/`.
- A failing test is a finding. Fix the game, not the test, unless the rules of the game changed.
- You can prove that a level can be finished, but not that it is fun. Say what the person should judge.
