"""Train the local learning strategies in reproducible, resumable stages.

Run: script/py.sh python -m nerdle_ml.train --lengths 8,10 --include-neural
The balanced preset collects several thousand teacher/self-play games per stage.
Reports record the validation baseline; a fixed 10% of answer classes stays unseen.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

from . import core, runtime


def source_fingerprint():
    digest = hashlib.sha256()
    paths = list((core.CORE / 'src').glob('*.[ch]')) + list((core.CORE / 'include').glob('*.h'))
    paths += list(Path(__file__).parent.glob('*.py'))
    for path in sorted(paths):
        digest.update(path.name.encode()); digest.update(path.read_bytes())
    return digest.hexdigest()


def stages(length: int, preset: str, include_neural: bool):
    if preset == 'quick':
        games, validation, value_rounds, epochs, ppo_rounds, episodes, neural_games, neural_epochs, neural_eval = 64, 16, 1, 3, 1, 16, 64, 2, 8
    elif preset == 'full':
        games, validation, value_rounds, epochs, ppo_rounds, episodes, neural_games, neural_epochs, neural_eval = 6000, 3000, 5, 60, 12, 1500, 12000, 12, 500
    else:
        games, validation, value_rounds, epochs, ppo_rounds, episodes, neural_games, neural_epochs, neural_eval = 2000, 1000, 3, 40, 4, 1000, 4000, 8, 80
    yield 'fit_f', ['--games', str(games), '--eval', str(validation), '--rounds', '2']
    yield 'value_iter', ['--games', str(games), '--eval', str(validation), '--iters', str(value_rounds), '--epochs', str(epochs)]
    yield 'ppo', ['--episodes', str(episodes), '--eval', str(validation), '--rounds', str(ppo_rounds), '--bc-episodes', str(episodes), '--bc-epochs', '4' if preset == 'quick' else '60']
    if include_neural:
        yield 'neural', ['--games', str(neural_games), '--epochs', str(neural_epochs), '--eval', str(neural_eval), '--beam', '16']


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--lengths', default='8,10')
    parser.add_argument('--preset', choices=('quick', 'balanced', 'full'), default='balanced')
    parser.add_argument('--include-neural', action='store_true')
    parser.add_argument('--workers', type=int, default=4)
    parser.add_argument('--device', choices=('auto','cpu','mps'), default='auto')
    parser.add_argument('--resume', action='store_true')
    args = parser.parse_args(argv)
    lengths = [int(item) for item in args.lengths.split(',')]
    if not lengths or any(length < 5 or length > 10 for length in lengths):
        parser.error('lengths must be in 5..10')
    fingerprint = source_fingerprint()
    status_path = core.ROOT / 'docs/data/training_status.json'
    old = json.loads(status_path.read_text()) if args.resume and status_path.exists() else {}
    completed = old.get('stages', []) if old.get('source_fingerprint') == fingerprint else []
    status = {'source_fingerprint': fingerprint, 'preset': args.preset, 'state': 'running', 'stages': completed}
    logs = core.ROOT / 'reports/ml'; logs.mkdir(parents=True, exist_ok=True)
    process = None
    try:
        for length in lengths:
            for module, options in stages(length, args.preset, args.include_neural):
                command = [sys.executable, '-u', '-m', f'nerdle_ml.{module}', '--len', str(length), '--workers', str(runtime.workers(args.workers)), *options]
                if module != 'fit_f': command += ['--device', args.device]
                key = f'{module}-{length}'
                if args.resume and any(stage.get('key') == key and stage.get('command') == command and stage.get('exit_code') == 0 for stage in completed):
                    print(f'[{key}] already complete', flush=True); continue
                print(f'\n[{key}] starting {args.preset} training', flush=True)
                with (logs / f'{key}.log').open('w') as log:
                    process = subprocess.Popen(command, cwd=core.ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1,
                                               env=dict(os.environ, PYTHONUNBUFFERED='1'))
                    status.update(current=key, child_pid=process.pid)
                    runtime.write_report(status_path,status)
                    for line in process.stdout:
                        log.write(line);log.flush();print(line,end='',flush=True)
                    code = process.wait()
                completed.append({'key':key,'command':command,'exit_code':code})
                status['stages']=completed
                if code:
                    status['state']='failed';runtime.write_report(status_path,status)
                    raise SystemExit(code)
                runtime.write_report(status_path,status)
        status['state']='complete';status.pop('child_pid',None)
        runtime.write_report(status_path,status)
        print('\nTraining stages complete. Run nerdle_ml.evaluate for reserved-set comparisons.',flush=True)
    except KeyboardInterrupt:
        if process is not None and process.poll() is None:
            process.terminate()
            try:process.wait(timeout=10)
            except subprocess.TimeoutExpired:process.kill();process.wait()
        status['state']='interrupted';runtime.write_report(status_path,status)
        raise


if __name__=='__main__':main()
