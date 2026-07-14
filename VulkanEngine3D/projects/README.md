# VKE Projects

Every runnable game or editor-authored application lives in its own directory
under `projects/`. Project-specific source, shaders, assets, tools, and
documentation stay inside that directory.

## Compiled projects

| Project | Purpose | Binary |
| --- | --- | --- |
| `backrooms` | Procedural first-person horror demo | `build/backrooms` |
| `coven` | Networked action game | `build/coven` |
| `netdemo` | Minimal peer-to-peer networking example | `build/netdemo` |
| `shooter` | Networked arena shooter | `build/shooter` |

Compiled projects contain a `CMakeLists.txt` calling
`vke_add_project(<name>)`. CMake discovers these directories automatically.

## Editor projects

| Project | Purpose | Open with |
| --- | --- | --- |
| `first_game` | Script and scene authoring example | `build/vke-editor projects/first_game` |

Editor projects contain `project.json`, `scenes/`, `scripts/`, and optional
`assets/`. Generated `.vke/` output is never committed.
