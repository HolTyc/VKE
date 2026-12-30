# Art direction

A garden at night, seen from above and slightly from the south. The dark is blue and green and still readable. Everything warm is light: lanterns, flames, the moth. If something is warm, it is good for the player.

Everything is made by `art/make_art.py` (pictures) and `art/make_sounds.py` (sounds). Both need only Python and Pillow. Run them again after changing a hedge, a lantern or the gate of a scene: the gardens and their light are painted from the scene files.

## Palette

| Use | Color |
| --- | --- |
| Night, the darkest shadow | #070b16 |
| Moonlit ground | #14283a |
| Hedge in the dark | #0f2a2c |
| Moonlight on leaves and metal | #5f8fa8 |
| Lit grass | #8fa04a |
| Lantern light | #ffb347 |
| Flame, the brightest color | #ffe9a8 |
| Moth wings | #f0d9a8 |
| Moth markings | #a8663a |
| Bat | #3b3560 |
| Bat rim | #8d84c9 |
| Bat eyes, the only cold red | #ff5a7a |
| Wind | #bfe3ea |

## Rules

- Shapes are soft and round. No outlines in black; an edge is a lighter or darker tone of the same color.
- Moonlight comes from the top left and is weak. Lantern light comes from the lantern and throws shadows behind hedges.
- An unlit lantern is cold blue metal on a ring of pale stones, so it can be found in the dark.
- Things that fly have a soft shadow below them. The bat is cold and violet, never warm.
- Sizes: 64 pixels are one unit. The moth is 1.7 units wide, a lantern 2 units high, the bat 2.4 units wide. Moving things are drawn at 96 to 128 pixels per unit.
- Lettering is drawn with a round pen in thin capitals, in the color of the flame. Buttons use the font of the engine.
- Bloom and dark corners are added by `shaders/screen.frag`.
