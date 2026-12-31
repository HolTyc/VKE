# Night Post

A small fox runs the last mail route over a sleeping city. Deliver the package
to the turquoise postbox at the right of each district. Reach the final postbox
to complete the shift. A gold air-mail stamp floats over one jump per district.
Bringing all three home earns a perfect shift.

- Start with Enter, Space, the A button or a mouse click.
- Move with A/D, the arrows or the left stick. Jump with Space, Up or A on a pad.
- Jump just before the edge. A short grace period forgives a slightly late jump.
- If you fall, retry the same route. R or Y on a pad restarts it too.
- After delivery the score travels to the next scene. The end screen offers a replay.

The first route teaches a single jump. The second climbs to the bell tower and
the third links three jumps at alternating heights. In the editor, select
**Roof tiles** on any route and paint a tile or erase it with the right mouse button.
`#` is the edge of a roof, `v` a wall, and `d`, `o` and `x` walls with a dark, a dim
and a lit window. An unbroken route should still pass `vke test NightShift`. The test
also checks the optional stamps and replay.

The **Music** of every scene is persistent, so one tune plays on through all of them
and through every retry. `python3 art/make.py` makes it, and the roof tiles.
See `art/STYLE.md` for the palette and review process.
