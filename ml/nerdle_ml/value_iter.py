"""ML-2：自对弈价值网络（拟合值迭代 / 近似策略迭代）。

学习 V(S)：“候选集为 S 时，按当前策略还需要猜几次（含下一次）”。
  1. 用当前策略自对弈（带 ε 探索），记录每个局面的特征 φ(S) 与真实剩余步数（蒙特卡洛目标）；
  2. 用均方误差训练 MLP：φ(S) → 剩余步数；
  3. 新策略 = 对 E4 排名前 K 的每个猜测 g，计算 1 + Σ_{非胜利桶} p_b·V(S_b)，取最小者（C 端 NB_STRAT_VALUE）；
  4. 在固定的留出题目上做基准，比之前好就保存，回到 1。
局面特征由 C 端 nb_features 计算（训练与推理同一份代码），推理也在 C 里，终端版可以直接使用。

用法：./script/py.sh python -m nerdle_ml.value_iter --len 10 --iters 5 --games 6000
输出：core/data/valueN.bin 与 docs/data/ml2_valueN.json
"""

from __future__ import annotations

import argparse
import json
import time

import numpy as np
import torch

from . import core, selfplay, runtime
from .export import MLP, save_mlp

DOCS = core.ROOT / "docs" / "data"


def train(model: MLP, x: np.ndarray, y: np.ndarray, epochs: int, lr: float, seed: int, device="cpu") -> tuple[float, float]:
    if len(x) < 2 or epochs < 1:
        raise ValueError("training needs at least two states and a positive epoch count")
    model.to(device)
    torch.manual_seed(seed)
    rng = np.random.default_rng(seed)
    idx = rng.permutation(len(x))
    n_val = max(1, len(x) // 10)
    val, tr = idx[:n_val], idx[n_val:]
    model.set_normalization(x[tr], y[tr])
    xt, yt = torch.tensor(x[tr], device=device), torch.tensor((y[tr] - float(model.out_bias)) / float(model.out_scale), device=device)
    xv, yv = torch.tensor(x[val], device=device), torch.tensor(y[val], device=device)
    opt = torch.optim.AdamW(model.parameters(), lr=lr, weight_decay=1e-4)
    sched = torch.optim.lr_scheduler.CosineAnnealingLR(opt, T_max=epochs)
    bs = 512
    for _ in range(epochs):
        perm = torch.randperm(len(xt), device=xt.device)
        for i in range(0, len(xt), bs):
            b = perm[i:i + bs]
            loss = torch.mean((model.raw(xt[b]) - yt[b]) ** 2)
            opt.zero_grad()
            loss.backward()
            opt.step()
        sched.step()
    with torch.no_grad():
        tr_mse = float(torch.mean((model(xt) - torch.tensor(y[tr], device=device)) ** 2))
        val_mse = float(torch.mean((model(xv) - yv) ** 2))
    return tr_mse, val_mse


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--len", type=int, default=10)
    ap.add_argument("--iters", type=int, default=5)
    ap.add_argument("--games", type=int, default=6000, help="每轮自对弈局数")
    ap.add_argument("--eval", type=int, default=3000, help="留出评测题数")
    ap.add_argument("--epsilon", type=float, default=0.15)
    ap.add_argument("--epochs", type=int, default=60)
    ap.add_argument("--lr", type=float, default=2e-3)
    ap.add_argument("--hidden", type=str, default="64,64")
    ap.add_argument("--keep", type=int, default=3, help="训练集保留最近几轮的数据")
    ap.add_argument("--book-moves", action="store_true", help="前两手走开局库（默认只用开局库的探测池）")
    ap.add_argument("--workers", type=int, default=0)
    ap.add_argument("--seed", type=int, default=23)
    ap.add_argument("--device", choices=("auto", "cpu", "mps"), default="auto")
    args = ap.parse_args(argv)
    runtime.positive(ap, args, ("games", "iters", "eval", "epochs", "keep"))
    if not 0 <= args.epsilon <= 1 or args.lr <= 0:
        ap.error("epsilon must be in [0,1] and lr must be positive")
    device = runtime.configure(args.seed, args.device)
    d = core.Dict.get(args.len)
    rng = np.random.default_rng(args.seed)
    eval_ans, pool = runtime.answer_split(d, args.eval, args.seed, args.games * args.iters * 2)
    curve_path = core.DATA / f"curve{args.len}.txt"
    curve = core.load_curve(curve_path)
    use_book = (core.DATA / f"book{args.len}.bin").exists()
    hidden = tuple(int(h) for h in args.hidden.split(","))
    final = core.DATA / f"value{args.len}.bin"
    tmp = core.DATA / f"value{args.len}.tmp.bin"

    def cfg(strategy, value=None):
        return core.Config(args.len, strategy, threads=runtime.workers(args.workers), curve=curve, use_book=use_book, book_moves=args.book_moves, value=value)

    t0 = time.time()
    base = core.bench(d, cfg("expected"), eval_ans)
    print(f"基线 E4：平均 {base['avg']:.4f} 步，最坏 {base['worst']}，失败 {base['fails']}（{time.time() - t0:.0f} 秒）")
    report = {"len": args.len, "args": vars(args), "device": str(device), "split": "equivalence-class-disjoint", "dict_hash": f"{d.hash:016x}", "validation_games": len(eval_ans), "baseline": {k: v for k, v in base.items() if k != "steps"},
              "iterations": []}
    best = float("inf")
    datasets: list[tuple[np.ndarray, np.ndarray]] = []
    model_path = None
    for it in range(args.iters):
        t0 = time.time()
        answers = pool[rng.choice(len(pool), size=min(args.games, len(pool)), replace=False)]
        spec = selfplay.PlaySpec(args.len, "expected" if model_path is None else "value", use_book=use_book,
                                 book_moves=args.book_moves, value_path=str(model_path) if model_path else None,
                                 curve_path=str(curve_path) if curve else None, epsilon=args.epsilon,
                                 seed=args.seed * 100 + it)
        data = selfplay.run(spec, answers, workers=args.workers or None)
        datasets.append((data["features"], data["remaining"]))
        datasets = datasets[-args.keep:]
        x = np.concatenate([a for a, _ in datasets])
        y = np.concatenate([b for _, b in datasets])
        t_play = time.time() - t0
        torch.manual_seed(args.seed + it)
        model = MLP(core.NB_FEATURES, hidden)
        tr_mse, val_mse = train(model, x, y, args.epochs, args.lr, args.seed + it, device)
        save_mlp(model, tmp)
        res = core.bench(d, cfg("value", core.Model(tmp)), eval_ans)
        improved = res["avg"] < best - 1e-9
        if improved:
            best = res["avg"]
            tmp.replace(final)
            model_path = final
        else:
            model_path = tmp  # 继续从最新模型出发自对弈
        print(f"第 {it + 1} 轮：自对弈 {len(answers)} 局（平均 {data['steps'].mean():.3f} 步，含探索）"
              f"→ {len(y)} 个局面，训练 MSE {tr_mse:.4f} / 验证 {val_mse:.4f}；"
              f"ML-2 平均 {res['avg']:.4f} 步，最坏 {res['worst']}，失败 {res['fails']}"
              f"{'  ★ 保存' if improved else ''}（{t_play:.0f}+{time.time() - t0 - t_play:.0f} 秒）")
        report["iterations"].append({"games": int(len(answers)), "states": int(len(y)), "train_mse": tr_mse,
                                     "val_mse": val_mse, "selfplay_avg": float(data["steps"].mean()),
                                     "bench": {k: v for k, v in res.items() if k != "steps"}, "saved": improved})
    if tmp.exists() and model_path != tmp:
        tmp.unlink()
    elif tmp.exists():
        tmp.unlink()
    report["best_avg"] = best
    DOCS.mkdir(parents=True, exist_ok=True)
    report["improved_over_baseline"] = best < base["avg"]
    runtime.write_report(DOCS / f"ml2_value{args.len}.json", report)
    if final.exists():
        print(f"最佳 ML-2：平均 {best:.4f} 步（基线 {base['avg']:.4f}），模型 {final}")
    else:
        print("ML-2 没有超过基线，未保存模型。")


if __name__ == "__main__":
    main()
