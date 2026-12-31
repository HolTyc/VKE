# Firefly Pond

Two to four frogs race for fireflies on a moonlit pond. Whoever has caught the
most after a minute wins.

- One player hosts and reads out the PIN. The others type it in the menu.
- Swim with WASD, the arrows or the left stick. Hop with Space or A on a pad.
  A hop into another frog pushes it away.
- The clock starts when the second frog arrives. Until then it is practice.
- After a round anyone can start the next one with R or Y on a pad.

`Frog` belongs to its player. `Pond` and every `Firefly` belong to the host, who
counts. `vke test` plays with two and three frogs, also with `--delay 150 --loss 5`.
To try it alone, start the packaged game twice, with `FIREFLIES=host` and
`FIREFLIES=127.0.0.1` in the environment. `art/make.py` draws all pictures.

The pond is as dark as **Moonlight** leaves it. Every firefly brings a light of its
own, so rocks and frogs cast shadows.
