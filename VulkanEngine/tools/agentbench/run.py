#!/usr/bin/env python3
"""Replay VKE tasks with disposable project copies. No model calls without --live."""
import argparse
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess as sp
import tempfile
import time
import tomllib

from grade import grade

HERE = Path(__file__).resolve().parent
TASKS = json.loads((HERE / 'tasks.json').read_text())


def prepare(engine, root, name, cli=None):
    if cli:  # what a person gets today: short instructions, and more through the tool
        sp.run([cli, 'new', root, '--template', TASKS[name][0], '--name', 'Trial'], check=True, stdout=sp.DEVNULL)
    else:  # the baseline: the engine's whole AGENTS.md
        template = engine / 'editor/templates' / TASKS[name][0]
        shutil.copytree(template, root, ignore=shutil.ignore_patterns('.vke', 'template.json', 'build'))
        if (root / 'gitignore').exists():
            (root / 'gitignore').rename(root / '.gitignore')
        shutil.copyfile(engine / 'AGENTS.md', root / 'AGENTS.md')
        if (root / 'AGENTS.md').stat().st_size > 32768:
            raise ValueError('Instructions exceed the 32 KiB project limit')
    settings = root / 'project.json'
    settings.write_text(settings.read_text().replace('{{NAME}}', 'Trial'))
    scene = root / 'scenes/main.scene'
    data = json.loads(scene.read_text())
    for entity in data['entities']:
        if name == 'walls' and entity['name'].startswith('Wall '):
            del entity['collider']
        if name == 'repair-lift' and entity.get('name') == 'Lift':
            entity['rigidBody']['kinematic'] = False
            entity['collider']['trigger'] = True
        if name == 'repair-player' and entity.get('name') == 'Player':
            entity['scripts'][0]['type'] = 'Playerr'
            player = root / 'scripts/Player.cpp'
            player.write_text(player.read_text().replace('speed;', 'speeed;', 1))
    if name == 'walls' or name.startswith('repair-'):
        scene.write_text(json.dumps(data, indent=2))
    return data


def run_trial(args, name, run):
    version = sp.check_output(['codex', '--version'], text=True, stderr=sp.DEVNULL).strip()
    model = args.model
    if not model:
        config = Path(os.getenv('CODEX_HOME', Path.home() / '.codex')) / 'config.toml'
        if config.is_file():
            with config.open('rb') as f:
                model = tomllib.load(f).get('model')
    if not model:
        raise ValueError('Supply --model to make the experiment reproducible')
    with tempfile.TemporaryDirectory(prefix='vke-trial-') as tmp:
        root = Path(tmp) / 'game'
        baseline = prepare(args.engine, root, name, args.cli)
        prompt = ('Edit only the project in this directory. Do not look outside it for any files '
                  'or use other agents. Use only the instructions here. '
                  + ('The vke CLI is available on PATH. ' if args.cli else '')
                  + TASKS[name][2] + ' End with a short summary.')
        env = os.environ.copy()
        if args.cli:
            env['PATH'] = str(args.cli.resolve().parent) + os.pathsep + env['PATH']
        cmd = ['codex', 'exec', '--json', '--ephemeral', '--no-subagents', '--no-read-memories',
               '--skip-git-repo-check', '--sandbox', 'workspace-write', '--web-search', 'disabled',
               '-m', model, prompt]
        started = time.monotonic()
        p = sp.Popen(cmd, cwd=root, stdin=sp.DEVNULL, stdout=sp.PIPE, stderr=sp.PIPE,
                     start_new_session=True, env=env, text=True)
        try:
            stdout, stderr = p.communicate(timeout=args.timeout)
        except sp.TimeoutExpired:
            os.killpg(p.pid, signal.SIGKILL)
            stdout, stderr = p.communicate()
        elapsed = round(time.monotonic() - started, 3)
        info = dict(task=name, trial=run, version=version, model=model, seconds=elapsed,
                    tokens={}, tool_calls=0, success=False, exit=p.returncode)
        for line in stdout.splitlines():
            try:
                event = json.loads(line)
            except ValueError:
                continue
            if event.get('type') == 'turn.completed':
                info['tokens'] = event.get('usage', {})
            item = event.get('item', {})
            if event.get('type') == 'item.completed' and item.get('type') in (
                    'command_execution', 'mcp_tool_call', 'file_change', 'web_search', 'tool_call'):
                info['tool_calls'] += 1
            if event.get('type') in ('error', 'turn.failed'):
                info['problem'] = str(event.get('message') or event.get('error'))[:350]
        if p.returncode:
            info.setdefault('problem', stderr[-350:] or 'Timeout or Codex launch failure')
        else:
            info.pop('problem', None)
            try:
                if not grade(root, name, baseline):
                    info['problem'] = 'Acceptance checks failed'
                else:
                    check = [args.cli, 'check', '--json'] if args.cli else [args.editor, '--compile-test', root]
                    result = sp.run(check, cwd=root, timeout=60, capture_output=True)
                    info['success'] = result.returncode == 0
                    if not info['success']:
                        info['problem'] = 'Project validation or script compilation failed'
            except (OSError, KeyError, ValueError, TypeError, IndexError, StopIteration, sp.TimeoutExpired) as e:
                info['problem'] = str(e)[:350]
        return info


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--live', action='store_true', help='Use Codex quota')
    parser.add_argument('--task', choices=TASKS, action='append')
    parser.add_argument('--include-3d', action='store_true')
    parser.add_argument('--runs', type=int, default=3)
    parser.add_argument('--timeout', type=int, default=600)
    parser.add_argument('--model')
    parser.add_argument('--engine', type=Path, default=HERE.parents[1])
    parser.add_argument('--editor', type=Path, default=HERE.parents[2] / 'build/vke-editor')
    parser.add_argument('--cli', type=Path)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()
    args.editor = args.editor.resolve()
    if args.cli:
        args.cli = args.cli.resolve()
    names = args.task or [k for k, v in TASKS.items() if args.include_3d or v[1] != '3d']
    if not args.live:
        for name in names:
            with tempfile.TemporaryDirectory() as tmp:
                root = Path(tmp) / 'game'
                baseline = prepare(args.engine, root, name, args.cli)
                try:
                    passed = grade(root, name, baseline)
                except (KeyError, StopIteration, FileNotFoundError, IndexError):
                    passed = False
                if passed:
                    raise RuntimeError(f'{name} passes before any edits')
                print(name, TASKS[name][2])
        return
    if args.runs < 1 or args.timeout < 1:
        parser.error('Runs and timeout must be positive')
    for run in range(1, args.runs + 1):
        for name in names:
            info = run_trial(args, name, run)
            print(json.dumps(info), flush=True)
            if args.output:
                with args.output.open('a') as f:
                    print(json.dumps(info), file=f)
            if info['exit'] and not info['tokens']:
                raise SystemExit('Codex did not complete. Stopping before spending further quota.')


if __name__ == '__main__':
    main()
