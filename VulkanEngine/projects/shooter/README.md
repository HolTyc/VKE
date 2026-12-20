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

A walled 44×44 multi-level yard: central deck at y=3 with four staircases,
four corner platforms (tall enough to fight beneath), and KayKit dungeon
props for cover — pillars, crates, barrel clutter under the platforms, low
barriers along the wall lanes (shoot over, hide behind) and vaultable tables
under the deck. Surfaces are textured (ambientCG tiles via the box-mapped
`level` shader: paving ground, concrete walls, plank stairs/deck, diamond-
plate platforms). All stairs walk without jumping (step-up assist); crates
and barrels need a hop. Weapons are Kenney Blaster Kit models — first-person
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
