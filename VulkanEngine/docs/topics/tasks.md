Grouping changes, undo, notes from the person, and working in a team.

```sh
vke status                         # open scene, selection, unsaved edits, notes, locks, conflicts
vke task begin "Add double jump"   # everything until "end" becomes one entry in the editor
vke task end
vke task list
vke task undo [ID]                 # keeps later edits, or reports where they overlap
```

- Run `vke status` first. "Make this bigger" means the entities under `selection`. Notes are wishes pinned to an entity or a place. Remove one with `vke note remove ID` when it is done.
- Locked entities belong to the person. Commands refuse to change them. Do not edit them in the file either.
- `conflicts` lists fields that you and the person both changed. Their value was kept.

## Several agents

```sh
vke task begin "Level 2" --copy    # prints the folder of a separate copy
cd <that folder>                   # work, check and test there
vke task end                       # checks and tests the merged project, then merges
```

- One owner for each file: levels are separate scenes, shared things are prefabs.
- If `end` reports a conflict, nothing was written. Take over the other version of the named fields in your copy, then run it again.
- The lead merges and talks to the person. `GAME.md` and `art/STYLE.md` hold what everyone must know.
- One agent is enough for a small game. More than four rarely help.
