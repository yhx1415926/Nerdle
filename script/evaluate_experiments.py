#!/usr/bin/env python3
"""Evaluate the learned curve and pure neural ablation on reserved answer classes.

Run after training: script/py.sh python script/evaluate_experiments.py --len 10
This never promotes a curve/model or changes the default E4 strategy.
"""
from pathlib import Path
import argparse
import hashlib
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'ml'))
import numpy as np
import torch
from nerdle_ml import core, neural, runtime


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--len', type=int, choices=range(5,11), default=10)
    parser.add_argument('--sample', type=int, default=1000)
    parser.add_argument('--neural-sample', type=int, default=80)
    parser.add_argument('--threads', type=int, default=4)
    parser.add_argument('--device', choices=('auto','cpu','mps'), default='auto')
    args = parser.parse_args()
    if args.sample < 1 or args.neural_sample < 1: parser.error('sample counts must be positive')
    device = runtime.configure(2026, args.device)
    dictionary = core.Dict.get(args.len)
    answers = runtime.heldout_answers(dictionary,args.sample,2026)
    report = {'len':args.len,'population':'reserved-test-classes','seed':2026,
              'dict_hash':f'{dictionary.hash:016x}','curve_results':[], 'artifacts':{}}
    for path in sorted((core.DATA).glob(f'*{args.len}*')):
        if path.is_file() and path.suffix != '.tmp':
            report['artifacts'][path.name] = hashlib.sha256(path.read_bytes()).hexdigest()
    for name, path in [('default',None),('learned',core.DATA / f'curve{args.len}.learned.txt')]:
        if path is not None and not path.exists(): continue
        curve = core.load_curve(path) if path else None
        result = core.bench(dictionary,core.Config(args.len,'expected',threads=args.threads,use_book=True,book_moves=False,curve=curve),answers)
        result.pop('steps');result['curve']=name
        report['curve_results'].append(result)
        print(f"ML-1 {name}: {result['games']} games, avg {result['avg']:.4f}, failures {result['fails']}",flush=True)
    path = ROOT / f'ml/models/neural{args.len}.pt'
    if path.exists():
        checkpoint = torch.load(path,map_location='cpu',weights_only=True)
        if checkpoint['format'] != 'nerdle-neural-v1' or checkpoint['length'] != args.len:
            raise ValueError('checkpoint format or length mismatch')
        model = neural.Guesser(args.len,**checkpoint['architecture']).to(device)
        model.load_state_dict(checkpoint['state_dict']);model.eval()
        t0=time.monotonic()
        steps = np.array([neural.play(model,dictionary,int(answer),16,device) for answer in answers[:args.neural_sample]])
        report['neural']={'games':len(steps),'solve_rate_6':float((steps<=6).mean()),'avg_capped_7':float(np.minimum(steps,7).mean()),
                          'fails_6':int((steps>6).sum()),'unsolved_10':int((steps>10).sum()),
                          'hist':[int((steps==row).sum()) for row in range(1,12)],'wall_s':time.monotonic()-t0,'device':str(device)}
        report['artifacts'][path.name]=hashlib.sha256(path.read_bytes()).hexdigest()
        print(f"ML-4 reserved test: {report['neural']}",flush=True)
    runtime.write_report(ROOT / f'docs/data/ml_experiments{args.len}.json',report)


if __name__=='__main__':main()
