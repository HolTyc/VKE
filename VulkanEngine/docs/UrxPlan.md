# URX 2 and embedded plan

Play games made with VKE on URX 2, a handheld console with an STM32.

Status: proposal, 2026-12-29. Nothing here is implemented. This is a bonus project beside the main [agent plan](AgentPlan.md), which does not depend on it.

URX is the owner's open-source handheld. Version 1 has an Arduino Nano Every, a 16×16 red LED matrix, a small OLED, six buttons and a buzzer. Version 2 is planned around an STM32.

It needs Phases 1 (understandable projects, `vke-core`), 2 (playtesting) and 4 (2D games) of the agent plan. The hardware prototype can start at any time.

## From idea to console

1. **Try the idea on the PC.** The "URX game" template starts with the console's screen size, buttons and colors, and all PC tools work: hot reload, Inspector, playtests, agents.
2. **Decide whether it is fun.** Most ideas stop here, and nothing was spent on the console version.
3. **Look at it as URX.** One switch in the editor shows the exact LED dots, colors and speed.
4. **Export.** `vke export urx2` checks the limits and writes one `.urx` file.
5. **Copy and play.** URX 2 appears as a USB drive. The file shows up in its menu.

A PC game that ignores the console's limits can still be a good PC game, but it will need new art and a new layout for 64×32 dots.

## Lessons from URX 1

From firmware 0.8.4 and the published schematic.

| Found | Consequence for version 2 |
| --- | --- |
| Changing one dot sends 64 bits by toggling pins in software. A full picture takes 2048 bits, although 512 would do. | Games draw into memory, and hardware (timer and DMA) sends finished pictures. |
| After any button event, all buttons are ignored for 200 ms, and games contain `delay()` calls of up to 250 ms. | Read all buttons 1000 times per second and debounce each one alone. Never wait inside a game. |
| Dots are only on or off. | Several brightness levels for each dot and color. |
| Three games are compiled into one firmware, and an update needs the Arduino IDE. | Games are separate files, copied over USB. |
| 6 KB of RAM and 48 KB of flash | 640 KB and 2 MB. |
| Sound is a buzzer with one tone at a time. | A small speaker with an I2S amplifier, for several sounds at once. |

## Proposed hardware

To be confirmed with a prototype.

| Part | Proposal |
| --- | --- |
| Chip | STM32H563: 250 MHz, 640 KB RAM, 2 MB flash in two banks, USB |
| Main display | RGB LED matrix, 64×32. Ready-made HUB75 panels with 2.5 mm pitch are 160×80 mm. |
| Second display | Keep an OLED for score and menus. It suits URX and leaves the main display free. |
| Storage | microSD for games, saves and sounds |
| Controls | Four directions, A, B, two shoulder buttons, menu |
| Power | USB-C and a larger cell. The panel may draw up to 12 W, which would empty URX 1's battery in under an hour, so the firmware limits brightness by the number of lit dots. |

## How it works on the console

| Part | Solution |
| --- | --- |
| Scenes, physics, scripts | The same source code as on the PC. Scenes and physics use no Vulkan and compile to about 68 KB on a PC with size optimization. The size on ARM has not been measured. |
| System and games | URXos sits in its own part of the flash. The selected game is copied from the microSD card into the game part and started. It calls URXos through a fixed, versioned function table. |
| `.urx` file | Compiled game, converted scenes, pictures and sounds, name, icon, version and checksum. No JSON or PNG is read on the device. |
| Drawing | A new software renderer for sprites, tilemaps and text. One 64×32 picture in full color is 6 KB. |
| 3D meshes, portals, custom shaders, network play | Not available. `vke check --target urx2` reports their use. |

## Steps

1. **Simulator.** The software renderer runs on the PC. The editor and `vke shot` show LED dots, and `vke test` runs the same code as the console, so agents need no hardware.
2. **Limits as errors.** A target file states memory, flash, display, colors, buttons and speed. `vke check --target urx2` compares the project with it.
3. **Proof on a development board** with a ready-made panel: one sprite, buttons and stable refresh. Measure power, speed and memory before designing a PCB.
4. **URXos 2**: menu, game loading, saves, settings and USB drive.
5. **`vke export urx2`** and the first exported game.
6. **PCB and case**, once the prototype has run real games.

Work needed in the core: replace `std::random_device`, separate `GameRuntime` and `Script` from `Application`, avoid allocating memory while a game runs, and allow 30 instead of 60 steps per second.

## Other displays

The target file and renderer allow other displays, but each needs its own games and art:

| Display | Picture data | Difficulty |
| --- | --- | --- |
| Reflective LCD, 400×240, 1 bit | 12 KB per frame | Easy. The Playdate console already uses this with an STM32. |
| LED cube, 16×16×16 | 12 KB at 24-bit color | Medium. A good first step to volumetric games. |
| Rotating volumetric panel, 128×64 with 400 slices | About 1.2 MB per turn at only one bit per color | Hard. At 10 turns per second that is 12 MB/s without pauses. Let the STM32 run the game and a second chip or FPGA drive the panel. |

URX 1 cannot run exported games, because 6 KB of RAM is too little for the engine core.

## Done when

- A console version of the Pickup game runs in the simulator and on real hardware. The same recorded input collects the same coins on both.
- It holds 60 pictures per second without visible flicker, and memory use stays level for 30 minutes.
- A button press is visible on the display within two pictures.
- A game goes from the editor to the console's menu in under a minute, without a programmer or an IDE.
- An agent turns a small 2D game into a URX game using only the simulator, and it works on the console without code changes.

## Risks

| Risk | Response |
| --- | --- |
| The simulator is faster than the console | Measure frame time and memory on the board early, and let the simulator warn when a game exceeds that budget. |
| The LED panel empties the battery too fast | Measure it on the prototype before choosing the panel, cell and case size. |

## Open questions

- RGB, or red with brightness levels? Red is closer to URX 1 and simpler. RGB allows more kinds of games.
- Is a console about 16 cm wide acceptable? A smaller one needs a custom LED board.
- What should it cost, and how long should the battery last?
