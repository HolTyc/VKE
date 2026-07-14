# VKE Skirmish

Peer-to-peer first-person arena shooter on the vke engine. Free-for-all,
projectile bolts, first to **10 kills** wins the round; up to 8 players.

```bash
cmake --build build -j$(nproc)   # after the usual cmake -S . -B build
./build/shooter
```

One player clicks **Host Game** and shares the 6-digit PIN; everyone else
types it and joins. Same LAN needs nothing else. Across the internet either
run `./build/vke-rendezvous` on a public machine and set
`VKE_RENDEZVOUS=that.host` on both ends, or join the host directly by
`ip:port` (UDP 47777 forwarded).

## Controls

| Input | Action |
|---|---|
| Mouse | look |
| WASD / Shift / Space | move / sprint / jump |
| LMB (hold) | blaster — fast, 25 damage |
| RMB | heavy shot — 1/s, slower bolt, 60 damage |
| Tab (hold) | scoreboard |
| Esc | pause menu (PIN, fullscreen, leave) |

## The arena

A walled 44×44 multi-level arena under a dusk sky dome (the `sky` shader — a
direction-shaded gradient, stars, and a sun disc that reads its position and
color from the scene's directional light), three layers deep:

- **Hallways** — the space under the perimeter bridges is enclosed into a
  full hallway ring: an inner wall with a central doorway per side and
  window parapets you can shoot through from either side but not climb
  (1.15 sill, 1.9 ceiling), lit by warm emissive ceiling strips, opening
  into the under-platform corner rooms at the intersections. Bridge legs
  and low barriers stand inside as obstacles; the ground spawns are tucked
  behind the hallway doorways.
- **The vault** — the under-deck space walled into a lantern-lit room with
  a doorway and a window band per side (doors sit beside each staircase,
  rotationally symmetric), vaultable tables inside.
- **The ring** — four corner platforms (fight beneath them) joined by the
  hallway roofs into an elevated lap of the whole arena: drop off anywhere
  over the low blue-lit rails, climb back up by the platform stairs or by
  jumping from the stacked-box piles parked beside the east/west bridges.

Chest-high L-walls on the diagonals put hard corners in the open midfield
(shoot over standing, hop on top), with KayKit pillars, crates and barrel
clutter filling in the ground cover. Surfaces are textured (ambientCG tiles via the box-mapped
`level` shader: paving ground, concrete walls, plank stairs/deck, diamond-
plate platforms) with per-texel relief and shine: normal and specular maps
are baked from the diffuse photos at startup (`Bake.hpp` — luminance height
field + Sobel, uploaded through `createTexture`, no extra image files). The
deck trim, energy bolts, lamp orbs at every point light and the muzzle flash
on the viewmodel use the engine's emissive materials, so they glow
independently of lighting. The warm directional sun casts stable, soft PCF
shadows from solid arena geometry, props, and animated players; the cool
corner lights and warm vault light continue to fill shaded areas. All stairs
walk without jumping (step-up assist);
crates and barrels need a hop. Weapons are Kenney Blaster Kit models — first-person
viewmodel and in every character's hand (glued to the rig's `handslot.r`
joint via `SkinnedModel::jointGlobal`).

## Design notes

- **Avatars** are animated low-poly characters (KayKit Adventurers +
  Skeletons, CC0 — 9 distinct heroes, one per peer id, tinted with the
  player color so bolts and nameplate still match). Only an invisible
  "player" anchor is networked (feet+0.55, yaw); each peer locally dresses
  every anchor it sees with a skinned-mesh puppet and picks its animation
  (idle / run / strafes / backpedal / airborne, Cheer for the round winner)
  purely from how the anchor moves — see `Characters.hpp`. Puppets are
  pooled and parked like bolts, never destroyed mid-match.
- **Nameplates**: each visible remote player gets their name and a chevron
  in their color, projected with the renderer's own camera math, occluded
  by walls (segment-vs-AABB line of sight) and faded/scaled by distance.
- **Bolts** come from a pooled set of networked entities: firing teleports a
  parked bolt to the muzzle, "despawning" parks it underground — teleports
  >8 units snap on remote peers, and no entity is destroyed mid-match (no
  `waitIdle()` hitches).
- **Damage**: the shooter detects hits against the replicas it sees
  (favor-the-shooter) and sends `Hit` to the victim; the victim owns its
  health and broadcasts `Death`; every peer folds the same death stream into
  the same scoreboard. Late joiners get a score snapshot from the host.
  1.2 s spawn shield after each respawn.
- **Sounds** are synthesized (miniaudio) — zaps, hitmarkers, fanfares; no
  audio assets. Enemy shots are panned/attenuated by where they happen.
- Hobby-grade security, same engine build required on all peers (both
  inherited from the engine's networking).

## Dev / smoke-test hooks (env vars)

- `SHOOTER_HOST=1` — host a session at startup; `SHOOTER_JOIN=<pin|host:port>`
  — join one (skips the menu).
- `SHOOTER_SPAWN=<idx>` — force a spawn point (0–3 corner platforms, 4–7
  ground mid-edges).
- `SHOOTER_LOOKAT=1` — aim the camera at the nearest remote player;
  `SHOOTER_AUTORUN=1` — run toward them, stopping 3.5 u away.
- `SHOOTER_DEBUG=1` — log anchor/puppet counts; combine with the engine's
  `VKE_SCREENSHOT=/tmp/f.ppm` to verify character rendering scripted:
  host + `SHOOTER_LOOKAT` in one process, join + `AUTORUN` in another.
