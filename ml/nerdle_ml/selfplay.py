"""多进程自对弈：用 C 求解器完整解题，记录每个局面（候选集）与从该局面起真实还用了几步。

记录的“剩余步数”包含当前这一步，所以候选只剩 1 个时剩余步数 = 1。
这正是 ML-1 的 f(H) 与 ML-2 的价值函数 V(S) 的训练目标（蒙特卡洛回报）。
"""

from __future__ import annotations

import multiprocessing as mp
import os
import random
import sys
from dataclasses import dataclass

import numpy as np

from . import core, runtime


@dataclass
class PlaySpec:
    length: int
    strategy: str = "expected"
    commutative: bool = True
    use_book: bool = False
    book_moves: bool = True
    value_path: str | None = None
    curve_path: str | None = None
    epsilon: float = 0.0  # 探索：以此概率在前 eps_k 个推荐里随机选
    eps_k: int = 4
    record_features: bool = True
    min_n: int = 3  # 只记录候选不少于此数的局面（1、2 个候选的值是解析的）
    seed: int = 1


_W: dict = {}


def _init(spec: PlaySpec):
    d = core.Dict.get(spec.length)
    value = core.Model(spec.value_path) if spec.value_path else None
    curve = core.load_curve(spec.curve_path) if spec.curve_path else None
    cfg = core.Config(spec.length, spec.strategy, spec.commutative, threads=1, use_book=spec.use_book,
                      book_moves=spec.book_moves, value=value, curve=curve)
    _W.clear()
    _W.update(d=d, solver=core.Solver(d, cfg), spec=spec, cfg=cfg, root=None, root_suggestions=None)


def _play(answers: list[int]):
    d: core.Dict = _W["d"]
    s: core.Solver = _W["solver"]
    spec: PlaySpec = _W["spec"]
    rows_l, n_l, rem_l, feats, steps_l = [], [], [], [], []
    for a in answers:
        rng = random.Random(spec.seed ^ (int(a) * 0x9E3779B1))
        s.reset(spec.seed ^ (int(a) * 0x9E3779B1))
        rec = []
        steps = 0
        while True:
            n = s.n()
            rows = s.rows()
            if n >= spec.min_n:
                f = None
                if spec.record_features:
                    if rows == 0:
                        if _W["root"] is None:
                            _W["root"] = s.features()
                        f = _W["root"]
                    else:
                        f = s.features()
                rec.append((rows, n, f))
            if spec.epsilon > 0 and n > 2 and rng.random() < spec.epsilon:
                # Root scoring uses a fixed solver seed and is identical across games.
                # Repeating this full-dictionary pass for every exploration game
                # dominated training time without changing the collected episodes.
                if rows == 0:
                    if _W['root_suggestions'] is None:
                        _W['root_suggestions'] = s.suggest(spec.eps_k)
                    sug = _W['root_suggestions']
                else:
                    sug = s.suggest(spec.eps_k)
                g = int(rng.choice(sug).guess) if sug else s.choose()
            else:
                g = s.choose()
            steps += 1
            if g == core.NONE:
                steps = 99
                break
            if g == a or (spec.commutative and d.cls(g) == d.cls(int(a))):
                break
            if steps >= 20:
                steps = 99
                break
            s.apply(g, d.feedback(g, int(a)))
        steps_l.append(steps)
        for rows, n, f in rec:
            rows_l.append(rows)
            n_l.append(n)
            rem_l.append(steps - rows)
            if spec.record_features:
                feats.append(f)
    return rows_l, n_l, rem_l, feats, steps_l


def run(spec: PlaySpec, answers: np.ndarray, workers: int | None = None, chunk: int = 64) -> dict:
    """并行自对弈。返回 rows、n、remaining（每个局面）、features（可选）与 steps（每局）。"""
    workers = runtime.workers(workers or 0)
    if chunk <= 0 or not len(answers):
        raise ValueError("self-play needs answers and a positive chunk size")
    parts = [answers[i:i + chunk].tolist() for i in range(0, len(answers), chunk)]
    # Linux 用 fork（快）；macOS 上 fork 与系统框架 / MPS 不兼容，用 spawn
    ctx = mp.get_context("fork") if sys.platform.startswith("linux") else mp.get_context("spawn")
    rows, ns, rems, feats, steps = [], [], [], [], []
    if workers == 1:
        _init(spec)
        results = map(_play, parts)
    else:
        pool = ctx.Pool(workers, initializer=_init, initargs=(spec,))
        results = pool.imap(_play, parts)
    for r, n, rem, f, st in results:
        rows += r
        ns += n
        rems += rem
        feats += f
        steps += st
    if workers != 1:
        pool.close()
        pool.join()
    out = {
        "rows": np.array(rows, dtype=np.int32),
        "n": np.array(ns, dtype=np.int64),
        "remaining": np.array(rems, dtype=np.float32),
        "steps": np.array(steps, dtype=np.int32),
    }
    if spec.record_features:
        out["features"] = np.stack(feats).astype(np.float32) if feats else np.zeros((0, core.NB_FEATURES), np.float32)
    return out
