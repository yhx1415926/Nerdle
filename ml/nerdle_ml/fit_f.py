"""ML-1：拟合 3Blue1Brown 的 f(H) 曲线。

E4（期望步数）需要一个函数 f：“候选集还剩 2^H 个时，平均还要猜几次”。3b1b 的做法是先用
最大熵策略（E3）大量模拟，记录每个局面的 (H = log₂|S|, 实际剩余步数)，再做回归。这里用单调
（保序）回归，因为不确定性越大需要的步数不应越少；然后用拟合出的 f 驱动 E4 再模拟一轮，
重新拟合（相当于一维特征上的值迭代），直到曲线稳定。

用法：./script/py.sh python -m nerdle_ml.fit_f --len 10 --games 6000
输出：core/data/curveN.txt 与 docs/data/ml1_curveN.json
"""

from __future__ import annotations

import argparse
import json
import time
from pathlib import Path

import numpy as np

from . import core, selfplay, runtime

DOCS = core.ROOT / "docs" / "data"


def isotonic(y: np.ndarray, w: np.ndarray) -> np.ndarray:
    """加权保序回归（PAVA），结果单调不减。"""
    blocks = [[float(y[i]), float(w[i]), 1] for i in range(len(y))]
    out: list[list[float]] = []
    for b in blocks:
        out.append(b)
        while len(out) > 1 and out[-2][0] > out[-1][0]:
            v2, w2, c2 = out.pop()
            v1, w1, c1 = out.pop()
            out.append([(v1 * w1 + v2 * w2) / (w1 + w2), w1 + w2, c1 + c2])
    res = []
    for v, _, c in out:
        res += [v] * int(c)
    return np.array(res)


def fit_curve(n: np.ndarray, rem: np.ndarray, width: float = 0.5) -> tuple[np.ndarray, np.ndarray, list]:
    x = np.log2(n.astype(np.float64))
    pts_x, pts_y, pts_w, table = [0.0, 1.0], [1.0, 1.5], [1e9, 1e9], []
    # n=1、n=2 是解析的：1 步；猜其中一个，对了 1 步、错了 2 步，平均 1.5
    mask = n >= 3
    if mask.any():
        edges = np.arange(np.log2(3) - 1e-9, x[mask].max() + width, width)
        idx = np.digitize(x[mask], edges)
        for b in np.unique(idx):
            sel = idx == b
            xs, ys = x[mask][sel], rem[mask][sel]
            pts_x.append(float(xs.mean()))
            pts_y.append(float(ys.mean()))
            pts_w.append(float(sel.sum()))
            table.append({"x": float(xs.mean()), "mean": float(ys.mean()), "count": int(sel.sum()), "std": float(ys.std())})
    order = np.argsort(pts_x)
    px, py, pw = np.array(pts_x)[order], np.array(pts_y)[order], np.array(pts_w)[order]
    py = isotonic(py, pw)
    # 合并 x 相同或过近的点，保证严格递增
    fx, fy = [px[0]], [py[0]]
    for a, b in zip(px[1:], py[1:]):
        if a - fx[-1] < 0.05:
            fy[-1] = max(fy[-1], b)
        else:
            fx.append(a)
            fy.append(b)
    if len(fx) > 64:
        keep = np.linspace(0, len(fx) - 1, 64).round().astype(int)
        fx, fy = list(np.array(fx)[keep]), list(np.array(fy)[keep])
    return np.array(fx), np.array(fy), table


def write_curve(path: Path, x: np.ndarray, y: np.ndarray, note: str):
    path.parent.mkdir(parents=True, exist_ok=True)
    with open(path, "w") as f:
        f.write(f"# f(H) 曲线（ML-1）：log2(候选数) 期望还需猜测次数（含最后一次）\n# {note}\n")
        for a, b in zip(x, y):
            f.write(f"{a:.4f} {b:.4f}\n")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--len", type=int, default=10)
    ap.add_argument("--games", type=int, default=6000)
    ap.add_argument("--rounds", type=int, default=2, help="第 1 轮用 E3 的数据，之后用 E4(f) 自身的数据")
    ap.add_argument("--eval", type=int, default=3000)
    ap.add_argument("--workers", type=int, default=0)
    ap.add_argument("--seed", type=int, default=11)
    args = ap.parse_args(argv)
    runtime.positive(ap, args, ("games", "rounds", "eval"))

    d = core.Dict.get(args.len)
    rng = np.random.default_rng(args.seed)
    eval_ans, pool = runtime.answer_split(d, args.eval, args.seed, args.games * args.rounds * 2)
    out_path = core.DATA / f"curve{args.len}.txt"
    report = {"len": args.len, "args": vars(args), "split": "equivalence-class-disjoint", "dict_hash": f"{d.hash:016x}", "validation_games": len(eval_ans), "rounds": []}

    base = core.bench(d, core.Config(args.len, "expected", threads=runtime.workers(args.workers)), eval_ans)
    print(f"E4 + 默认曲线：平均 {base['avg']:.4f} 步，最坏 {base['worst']}，失败 {base['fails']}")
    report["baseline"] = {k: v for k, v in base.items() if k != "steps"}
    best_avg, data_curve, best_fit = base["avg"], None, float("inf")
    learned_path = core.DATA / f"curve{args.len}.learned.txt"
    for r in range(args.rounds):
        strategy = "entropy" if r == 0 else "expected"
        answers = pool[rng.choice(len(pool), size=min(args.games, len(pool)), replace=False)]
        t0 = time.time()
        spec = selfplay.PlaySpec(args.len, strategy, record_features=False, min_n=1, use_book=False,
                                 curve_path=str(data_curve) if data_curve else None, seed=args.seed + r)
        data = selfplay.run(spec, answers, workers=args.workers or None)
        x, y, table = fit_curve(data["n"], data["remaining"])
        round_path = core.DATA / f"curve{args.len}.round{r + 1}.txt"
        write_curve(round_path, x, y, f"第 {r + 1} 轮，数据来自 {strategy}，{len(answers)} 局，{len(data['n'])} 个局面")
        res = core.bench(d, core.Config(args.len, "expected", threads=runtime.workers(args.workers), curve=core.load_curve(round_path)), eval_ans)
        dt = time.time() - t0
        print(f"第 {r + 1} 轮（数据来自 {strategy}）：{len(data['n'])} 个局面，E4 + 拟合曲线 平均 {res['avg']:.4f} 步，"
              f"最坏 {res['worst']}，失败 {res['fails']}（{dt:.0f} 秒）")
        report["rounds"].append({"source": strategy, "games": int(len(answers)), "states": int(len(data["n"])),
                                 "selfplay_avg": float(data["steps"].mean()), "curve": {"x": x.tolist(), "y": y.tolist()},
                                 "bins": table, "bench": {k: v for k, v in res.items() if k != "steps"}})
        if res["avg"] < best_fit:
            best_fit = res["avg"]
            learned_path.write_text(round_path.read_text())
        data_curve = round_path  # 下一轮用本轮曲线驱动 E4 产生数据
        if res["avg"] < best_avg - 1e-9:
            best_avg = res["avg"]
            out_path.write_text(round_path.read_text())
            report["chosen_round"] = r + 1
    for r in range(args.rounds):
        p = core.DATA / f"curve{args.len}.round{r + 1}.txt"
        if p.exists():
            p.unlink()
    if "chosen_round" not in report:
        print("拟合曲线没有优于默认曲线，未写入 curve 文件。")
    DOCS.mkdir(parents=True, exist_ok=True)
    report["promoted"] = "chosen_round" in report
    report["learned_avg"] = best_fit
    runtime.write_report(DOCS / f"ml1_curve{args.len}.json", report)
    print(f"拟合曲线 {learned_path}；默认策略{'已更新' if report['promoted'] else '保留原曲线'}；报告 docs/data/ml1_curve{args.len}.json")


if __name__ == "__main__":
    main()
