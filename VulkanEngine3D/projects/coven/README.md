# Coven — 1v1 squad wizard duel

Top-down 3D wizard battle in an enchanted forest, built on VKE. Each player
commands a small **coven** of wizards. Every wizard knows exactly **one
spell**, so *your squad is your spell bar*: recruiting a wizard adds a button,
losing one removes it for the rest of the match. Wipe the enemy coven to win.

Modes: **Practice vs AI** and **online 1v1** (host shows a 6-digit PIN, the
opponent joins with it — LAN works out of the box; over the internet both
sides set `$VKE_RENDEZVOUS` to a reachable `vke-rendezvous` server).

Before every fight a **pick screen** lets each player choose their two
starting wizards (specials excluded) and the host picks the battleground:
the **Enchanted Forest** (trees block bolts and movement) or the
**Graveyard** (crypts and dead trees block everything, but gravestone rows
are shoulder-high — they block movement while bolts fly right over, so
"cover" means something different there).

## Controls

| Input | Action |
|-------|--------|
| LMB | select a wizard (drag = box select, Shift = add; clicking a HUD card also selects) |
| RMB | move selected wizards (nothing selected = move everyone) |
| 1–5 | cast that coven member's spell at the cursor |
| A / Space | select all |
| R | rematch after the duel ends (host decides when online) |
| Esc | back to the menu · F11 fullscreen |

## The wizards

| Wizard | Role | Spell | HP | Speed | CD |
|--------|------|-------|----|-------|----|
| Ember | Attack | Fire Bolt — fast bolt, 26 dmg, blocked by trees | 80 | 6.8 | 2.0s |
| Gale | Attack | Blade Fan — 3 short-range blades, 12 dmg each | 70 | 7.4 | 3.5s |
| Bloom | Support | Heal Burst — heals allies in the area for 30 | 115 | 5.2 | 6.0s |
| Wisp | Support | Quicken — allies gain +60% speed for 3s | 85 | 7.0 | 8.0s |
| Thorn | Control | Root Vines — telegraphed area root, 1.6s | 90 | 6.0 | 7.5s |
| Frost | Control | Frost Field — telegraphed area slow, 2.5s | 95 | 5.6 | 6.5s |
| ★ Aldous | Control | Time Stop — stops EVERY enemy wizard for 4s, global | 100 | 5.4 | 20s |
| ★ Kamnous | Support | War Chant — ALL allies deal +50% damage for 10s, global | 95 | 5.8 | 16s |

★ = special: global effects, no aiming, very long cooldowns. Time Stop can't
be dodged — the counterplay is focusing Aldous down or baiting the cast.

Wizards are fully animated KayKit characters (CC0, `assets/models/kaykit/`)
on the engine's skinned pipeline: **your coven and the neutrals are living
mages, the enemy coven is skeletal** (each player sees their own side as the
living ones), tinted by role, walking/casting/cheering with real clips. The
fallen play their death animation and stay down as the battlefield memorial.
Fire bolts stretch into comets; status rings under each wizard still show
selection, roots, slows, haste and War Chant.

Every match rolls a random shrine layout
(2–5 shrines from fixed symmetric spots; mirrored pairs hold the same wizard
type, so it stays fair) with random neutral wizards. Stand on a shrine
uncontested for 3 seconds to recruit — a coven caps at 5. Control spells
telegraph before they land, so watch the ground and dodge.

## Look & feel

Both battlegrounds are textured (ambientCG, CC0 — see
`assets/textures/SOURCES.txt`) through a project-local `toontex` shader:
the engine's banded toon lighting sampling a world-space box-mapped albedo,
so tiles stay square on every scaled primitive. The forest walks on lush
moss (the hedge walls wear it too), the graveyard on dead patchy earth with
slate crypts, gravestones and bark-clad dead trees; `applyMap` swaps the
ground texture and regrades lights per map. The HUD is a fantasy skin —
night-violet panels with gold corner brackets, Cinzel Decorative titles and
wizard names over Almendra body text (SIL OFL, `assets/fonts/`), category
gems, and ornate victory/defeat banners. Every wizard also carries a small
identity badge over its health bar — a category-colored coin (red attack /
green support / purple control, same read as the spell-bar gems) holding
your hotkey digit on your own coven or the role's initial on everyone else's
— so squads stay readable at a glance mid-fight. Dev hooks: `COVEN_PRACTICE=1`
starts a practice match at launch (`COVEN_MAP=1` = graveyard) for scripted
screenshots via the engine's `VKE_SCREENSHOT`.

Sound (`src/sound.hpp`/`sound.cpp`) is entirely procedural — no audio assets
ship with the game. Every spell cast (each of the 8 roles has its own
recognizable cue), impact, death, recruit chime, victory/defeat stinger and
UI blip is synthesized once at startup from simple oscillator/noise
primitives and played back through miniaudio (`ma_engine`); two looping
ambience beds (forest wind, graveyard drone) crossfade on `applyMap`.
Positional sounds pan/attenuate around the camera's focus point rather than
using true 3D spatialization, which suits the top-down camera better. A
volume slider lives on the main menu.

## Multiplayer model (for the curious)

`src/proto.hpp` documents it: the host is the gameplay authority (damage,
heals, roots, recruits, deaths), each peer simulates and streams its own
coven's movement at 20 Hz, casts are reliable events mirrored as visuals on
both sides, and an unreliable 12 Hz state broadcast keeps the client
converged (it derives damage numbers / deaths / recruits from state diffs).
Honest hobby netcode: the PIN gates entry, traffic is unencrypted UDP, 1v1
only. `test_proto.cpp` (scratchpad) round-trips every packet type headlessly.

## Build & run

```bash
cmake -S . -B build          # once, from the repo root (new project dir needs a reconfigure)
cmake --build build -j$(nproc)
./build/coven
```

## Playing with a friend on macOS

Coven runs on macOS through MoltenVK, and **Linux ↔ macOS cross-play works**
(the wire protocol is byte-identical on both; x86-64 and Apple Silicon are
both little-endian). One-time Mac setup:

1. Install the LunarG **Vulkan SDK for macOS** (bundles MoltenVK):
   https://vulkan.lunarg.com — then open a fresh terminal so `$VULKAN_SDK` is set.
2. `brew install cmake glfw glm glslang`
3. Build as on Linux: `cmake -S . -B build && cmake --build build -j`
   — the editor target is skipped on macOS, but every game in `projects/`
   builds, Coven included.
4. Both sides must build the same repo version (online play is
   protocol-version-checked and will say so otherwise).

Then duel as usual: one side hosts, the other joins with the PIN — same LAN
works out of the box; over the internet point `$VKE_RENDEZVOUS` on both ends
at a `vke-rendezvous` server, or the host port-forwards UDP 47777 and the Mac
joins via `ip:port`.

Engine notes: MoltenVK support is compiled in only on Apple builds
(`__APPLE__`-guarded portability extensions in `VulkanContext`), and all
cursor/HUD math uses window coordinates (`Window::windowExtent()`) so
Retina's 2× framebuffer doesn't skew picking — on Linux both changes are
no-ops by construction.

## Roadmap

1. ~~Gray-box: squad control, 3 roles, shrines, AI opponent~~
2. ~~Online 1v1, 6 wizard variants, randomized shrine layouts, polish pass
   (post-process grade/mist/vignette, damage numbers, kill feed, tooltips,
   telegraphs, fireflies, menus)~~ (this)
3. Balance from real duels; smarter AI (dodges telegraphs, focuses fire)
4. ~~Audio (miniaudio like backrooms)~~ (procedural — see "Look & feel");
   proper low-poly models (`.obj`); match timer + sudden-death shrink to
   prevent stalling
