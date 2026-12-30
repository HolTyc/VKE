# Art direction

Chunky storybook dungeon, seen by candle light. The CC0 KayKit models (skeletons, barrels, crates, pillars)
set the tone: few polygons, thick rounded edges, flat hand-painted color, no fine noise. Everything we make
ourselves has to sit next to them without standing out.

## Palette

| Use | Color |
| --- | --- |
| Wall stone, warm | #7b7068 |
| Wall stone, cool | #5f646c |
| Floor slabs | #6b655d |
| Mortar, gaps | #2a2725 |
| Moss, always near water | #56683f |
| Dark wood | #5a3d28 |
| Iron | #44484f |
| Brass, things you can use | #d29a3a |
| Bone | #d9cfb4 |
| Wax | #efe3c2 |
| Candle and torch light | #ffb060 |
| Mist, moon light, water | #28424e |

## Rules

- **Warm means people, cold means the crypt.** Candle and torches are orange. Fog, water and the moon are blue-green.
- **Torches mark the way.** A torch hangs at every place a player should walk to next. Dead ends stay darker.
- **Brass means "use me".** Key, crank, winch, counterweight and bell rope carry brass or gold and nothing else does.
- Shapes are bevelled blocks, about 3 cm to 6 cm of bevel, set by hand: small offsets, never a perfect line.
- The grid is 4 m, a storey is 4 m, stairs rise 4 m on 8 m. Eye height is 1.6 m.
- One texture atlas for all our pieces: `assets/textures/atlas.png`, 4 x 4 fields of 512 pixels, 256 pixels per meter.
  Its brightness also serves as height for the bumps in `shaders/crypt.frag`.
- Text is wax colored on a nearly black panel, sizes 22 to 72. No red except when a skeleton hunts you.

## Sources

`art/kit.py` draws the atlas and builds all models, `art/sounds.py` makes all sounds, `art/levels.py` writes all
scenes and prefabs. Run them from the project folder, then `vke check`. Do not edit their output by hand.
