# Moebius

A small robot learns that the way over there can be the way over here. A short
first and third person game that tests movement, views and portals in VKE.

- **Player:** a wind-up robot, 1.2 m tall. Runs, strolls, jumps, carries, dances.
- **Looper:** a portal gun around a Möbius strip that rolls through itself. Mint
  and pink portals stick to light walls.
- **Views:** the robot's own eyes, over the shoulder (V), and a camera that
  circles the stage. The outside camera follows through portals.

| Room | Tests |
| --- | --- |
| 1. Find your feet | Running, jumping, a moving platform, both views |
| 2. Over there is over here | Taking the gun, portals, carrying a power cell, a pad and a door |
| 3. A long way down is a long way across | Keeping momentum through portals |
| Finale | Stand still on the stage |

| Input | Action |
| --- | --- |
| WASD, mouse, Space, Shift | Move, look, jump, stroll |
| Left / right mouse | Mint / pink portal |
| E, V, R | Carry, change the view, back to the checkpoint |

## Working on it

Open the folder with `build/vke-editor VulkanEngine/projects/moebius`.

| To change | Run |
| --- | --- |
| Models and animations | `blender -b --factory-startup -P art/build_art.py` |
| Level, textures, sounds | `python3 art/build_level.py` (overwrites `scenes/main.scene`) |
| Shaders | `shaders/build.sh`, then reopen the project |
| Check that it can be finished | `art/playtest.sh <folder for pictures>` |

`art/STYLE.md` describes the look, `ENGINE_REQUESTS.md` what the engine lacks.
