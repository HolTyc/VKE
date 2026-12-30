# Engine requests

For each gap record the need, workaround and proposed engine change. "Guess" marks a place where the
documentation gave no answer and I had to try something out.

## Documentation

1. **No reference of the script API.** `vke schema` covers components, but nothing lists the members of `Network`,
   `Input`, `Audio`, `Physics`, `Script`, or the C++ names of the components. The docs name `network().state()` without
   its values, `failReason()` without its type, `physics()` without any function. *Workaround:* wrote
   `Show<decltype(&vke::Network::host)>` with an undefined template and read the signatures out of the compiler errors
   (about 45 guesses in 3 builds). *Proposal:* `vke docs api` or `vke schema --cpp`: one generated line per public
   function, enum value and component struct (`particles` is `ParticleEmitterComponent`, `ui` is `UIComponent`).
2. **`vke docs scripts` sends the reader to a topic "physics" that does not exist.** `physics().raycast(...)` exists but
   is not described anywhere (arguments, what it does in 2D, whether it sees triggers). *Proposal:* add the topic.
3. **Ending the game from a script is not documented.** A title screen needs "Quit". *Proposal:* `quit()` in `Script`.
4. **The list of key names in `vke docs input` is only an excerpt.** `Backspace` and `PadBack` work, `PadStart` was a
   guess as well. The number pad has no names at all (`Num0`
   is unknown), although a PIN is what one types there. *Proposal:* print the whole list, it fits in three lines, and add the number pad.
5. **Script values of a spawned entity.** A thrown ball needs to know its range and thrower. `get<MyScript>()` does not work
   and the docs do not say how to hand a value to something just spawned, nor whether `onStart` runs inside `spawn()` or
   later. *Workaround:* a queue in a shared header that the new script reads in `onStart`. *Proposal:* `spawn(prefab,
   position, {{"range", 4.f}})`, or `spawned->script<Ball>()`.
6. **A new project from the empty template is 3D** (version 1 scene, sun, perspective camera). Turning it into 2D meant
   rewriting `project.json` and the scene by hand, and the docs mention `"dimension"` only in one example.
   *Proposal:* `vke new DIR --2d`.
7. **`press()` and `hold()` with menus.** The docs say they take actions. `hold("move_y", -1)` does not move the focus of
   the UI, although Down is bound to it, while the key name `press("Down")` works. I found out by trying.
   *Proposal:* say that key names are allowed, and let the focus follow actions that contain the arrow keys.
8. **`vke docs multiplayer` does not say** whether `peers()` contains oneself (it does not), whether a PIN that nobody
   answers ever fails and after how long, or that a peer number is given out again after somebody left. I wrote a
   three-player probe to find out. *Proposal:* three sentences.
9. **Printing from a test.** `std::cout` in a playtest appears nowhere, and `vke::log` only in `--json`. I wrote my own
   file from the test. *Proposal:* show both under the test when it fails, and always with `--verbose`.

## Engine

1. **The focus of the UI cannot be set from a script.** While "Start" was disabled the focus went to "Leave", and it stayed
   there when "Start" became enabled: the host would press Enter and close the session. *Workaround:* never disable the
   button, and do not show "Leave" to guests. *Proposal:* `ui->focus()`, and "a button with a lower order that becomes
   enabled takes the focus if the person has not moved it".
2. **`order` is drawing order and focus order at once.** A panel behind buttons needs a lower order than the buttons, but
   buttons drawn late are also focused late. *Workaround:* negative orders for everything behind. Works, but nothing
   says that negative values are fine.
3. **Textures repeat, also in 2D and UI.** A sprite whose lower edge is opaque gets a thin line above its upper edge
   (fence, portraits). It took a zoomed picture to understand. *Workaround:* transparent last rows. *Proposal:* clamp
   sprites and UI images, or `"repeat": false`. The docs mention repetition only for 3D materials.
4. **`background` of a `text` widget is ignored** without a warning, although `vke schema ui` lists it for every kind. I
   wanted dark labels behind the names. *Workaround:* a second widget with a picture. *Proposal:* draw it, or let
   `vke check` say that this kind has none.
5. **`session().get("here", 0)` returns 0 for a stored bool `true`.** The docs say that types have to match, but the
   mistake is silent, and a playtest then accuses the game. It cost me a look at four pictures. *Proposal:* warn once
   ("here holds a bool, asked for an int"), or convert between bool, int and float.
6. **A copy starts with the owner's current child transforms, not with those of the prefab.** My wall grows out of the
   ground in 0.2 seconds by scaling a child. The guest's `onStart` found the child at 0.24 instead of 2.08 and kept that
   as "full size": a wall that was a thin line on one screen only. Every test passed, a picture showed it.
   *Workaround:* the rest pose is a property. *Proposal:* document it ("a copy begins as the owner's entity is now,
   children included, afterwards children are not synced"), or send only what differs on purpose.
7. **Looking at all players at once.** This bug was visible only on the guest's picture. I wrote a script that puts the
   pictures of all players side by side. *Proposal:* `shot()` in tests with several players also writes one joined picture.
8. **Two actions on one key are not reported.** In the match B on the gamepad was both "build" and "back": two walls
   within 2.5 seconds left the game. I noticed only while writing the table of controls. *Workaround:* an action of its
   own for leaving. *Proposal:* `vke check` could list keys with several actions as a hint.
9. **Text has no outline or shadow**, so white or colored words are hard to read on snow. *Workaround:* a dark picture
   behind every label, 9 further widgets that have to be moved along. *Proposal:* `outline` and `shadow` for text.
10. **Labels that follow something in the world.** I convert units to pixels by hand (48 per unit at `orthoSize` 7.5).
    *Proposal:* `worldToScreen(position)`, or `ui.follow` with an entity.
11. **Many similar widgets.** The four score panels are 4 x 13 widgets with absolute offsets, 122 widgets in both scenes. I
    generated the scene with a script of my own. *Proposal:* say in `vke docs ui` whether widgets can have a parent
    and move with it, so that a panel can be a prefab.

## What worked well

- Hosting, joining late, losing a player and changing the scene worked at the first try with `VKE_SYNC` and `request`.
- `vke test --delay 100 --loss 3` with several players in one test. Ten runs gave identical events and positions.
- Speed: 12 seconds for ten tests with up to five players. That made it easy to test and look often.
- `vke shot` and the pictures of failed tests.
