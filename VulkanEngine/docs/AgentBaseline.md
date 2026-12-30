# VKE agent baseline

Both authorized pilots used fresh copies of the original Pickup template and
`VulkanEngine/AGENTS.md` from revision `88edb01` on 29 December 2026.
The baseline executable was the Release build of that revision. The original
14 CTest cases passed in 30.71 s. Codex CLI 0.180.0 used the configured
`gpt-6.3-astra` model, local workspace writes, ephemeral sessions, no web
search and no subagents. The project copies had no new CLI tools.

| Trial | Task | Acceptance | Seconds | Input | Cached input | Output | Reasoning output | Tool calls |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | bridge | pass | 35.617 | 129355 | 105628 | 1174 | 149 | 12 |
| 2 | bridge | pass | 43.934 | 130008 | 106169 | 1462 | 229 | 12 |

Cached input and reasoning output are subsets of the corresponding counts.
Time covers the Codex process. The grader then checked that the original
entities survived, the new platform had a solid static box and a teal sprite
with the requested placement and size, a seventh coin used the prefab in the
right place and the editor could compile and load the project scripts.

The same job passed twice. This gives no measured pass rate for the other
tasks, comparison between teams or evidence of token savings. Each additional
full run of the first ten tasks would require 30 Codex sessions. The owner
limited live trials to two. See the [benchmark](../tools/agentbench/README.md)
for how to reproduce and extend the measurement.
