# Agent tasks

Run from the checkout root with Python 3.11+. Without `--live` the runner
makes disposable projects, applies fault fixtures and checks that none of
the original projects already pass. No Codex quota is used.

```sh
python3 VulkanEngine/tools/agentbench/run.py --include-3d
python3 VulkanEngine/tools/agentbench/run.py --live --task bridge --runs 1 --output build/results.jsonl
python3 VulkanEngine/tools/agentbench/run.py --live --cli build/vke --output build/results.jsonl
```

The last command runs six 2D, two network and two repair tasks three times
each. Adding `--include-3d` runs six more tasks three times each. Use
`--model` to pin the model, otherwise the CLI model in config.toml is used.
`--engine` chooses the folder containing AGENTS.md and editor/templates.
`--editor` chooses the baseline vke-editor with the matching build paths.
The live runner uses trusted native projects only. The grader and task bank
remain outside the temporary workspace and never enter the prompt. The
workspace-write policy does not guarantee confidentiality on a shared host.
Use a dedicated account or isolated machine for adversarial evaluation.
Structural checks measure the requested project edits and compilation.
For behavioral acceptance, run the runtime playtests as well.
