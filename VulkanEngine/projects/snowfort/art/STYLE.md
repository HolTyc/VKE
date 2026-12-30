# Art direction

**Feeling:** the last half hour outside before being called in. Cold violet dusk on the snow, warm light from the
windows. Friendly picture-book shapes, nothing sharp or violent.

Everything is drawn by scripts: `python3 art/make_art.py` and `python3 art/make_sounds.py` write into `assets/`.
Change the scripts, not the pictures.

## Palette

| Use | Colors |
| --- | --- |
| Snow in light, in shade, in deep shade | `#dfe6fa` `#a9b4dc` `#7683b8` |
| Night: outline, dark wood, roofs' shadow | `#2a2547` `#463a5e` `#5a5488` |
| Warm: window, lamp glow, wood | `#ffd98a` `#ffab4f` `#9a6248` |
| Skin, blush | `#f7cfae` `#ef9a86` |
| Ice | `#bfeaff` `#7cc4ee` |
| Player red, blue, green, gold | `#e4483f` `#2f86e8` `#3fae5a` `#f5b52e` |

The four player colors belong to players. Nothing else in the village uses them at full strength.

## Rules

- **View:** from above at an angle. Fronts of things are visible, the feet are the position. What is lower in the
  picture stands in front.
- **Scale:** background 96 pixels per unit, a child is 1.5 units tall and mostly head. Frames are 160x160 with 4 empty
  pixels at the edge.
- **Outline:** `#2a2547`, 3 pixels, around every object that matters for play. Houses and trees have thinner, softer ones.
  The ground has none.
- **Light:** soft from the top left, shaded with violet, never with grey or black. Windows and lamps lay warm pools on
  the snow.
- **Who is who:** coat, hat and ring on the ground have the player's color, and every player has another hat:
  red a bobble hat, blue a hat with ear flaps, green a long pointed hat, gold a wide-brimmed one. Shape works without color.
- **Frozen:** a block of ice around the child with snow on top. The color still shows through.
- **Interface:** dark violet rounded panels, white text, player color as an edge. Symbols instead of words where possible:
  hearts for warmth, snowballs for snow, stars for rounds.

## Animation

Down, up and side; left is the mirrored side view. Idle 2 frames, run 6, charge 2, throw 3, scoop 4, hurt 1, frozen 1, cheer 2.
