"""ML-3：策略梯度（PPO）——在 E4 推荐的前 K 个猜测里学会选哪一个。

动作：当前局面下按 E4 排名的前 K 个猜测；每个动作用 C 端 nb_action_features 描述
（期望信息量、猜中概率、最大桶占比、期望剩余候选、是否候选、E4 期望步数、价值网络估计……）。
策略：打分网络 s_θ(x_a)，softmax 得到选择概率。奖励：每猜一次 −1，6 次内没猜中再 −5。
训练：可先模仿 E4（行为克隆）打底，再用 PPO（裁剪目标 + 熵正则）自对弈改进；
优势函数的基线取“E4 估计的剩余步数”。候选 ≤ 12 个时走精确残局解，不作为学习决策。

用法：./script/py.sh python -m nerdle_ml.ppo --len 10 --rounds 12 --episodes 1500
输出：core/data/policyN.bin 与 docs/data/ml3_policyN.json
"""

from __future__ import annotations

import argparse
import json
import multiprocessing as mp
import os
import sys
import time

import numpy as np
import torch

from . import core, runtime
from .export import MLP, numpy_forward, save_mlp, to_numpy_params

DOCS = core.ROOT / "docs" / "data"
ENDGAME = 12
FAIL_PENALTY = 5.0

_W: dict = {}


def _init(length, k, value_path, curve_path, use_book, seed):
    d = core.Dict.get(length)
    value = core.Model(value_path) if value_path else None
    curve = core.load_curve(curve_path) if curve_path else None
    cfg = core.Config(length, "expected", threads=1, top_k=k, use_book=use_book, book_moves=False, value=value,
                      curve=curve)
    _W.clear()
    _W.update(d=d, s=core.Solver(d, cfg), k=k, root=None, seed=seed)


def _decision(s: core.Solver, k: int):
    sug = s.suggest(k)
    ids = np.array([x.guess for x in sug], dtype=np.uint32)
    feats = np.stack([s.action_features(int(g)) for g in ids])
    return ids, feats


def _episodes(job):
    params, answers, temperature, greedy, teacher = job
    d: core.Dict = _W["d"]
    s: core.Solver = _W["s"]
    k = _W["k"]
    out = []
    for a in answers:
        a = int(a)
        rng = np.random.default_rng((_W["seed"] ^ (a * 0x9E3779B1)) % (1 << 63))
        s.reset(int(a) * 2654435761 % (1 << 63))
        steps, traj = 0, []
        while True:
            n = s.n()
            if n <= ENDGAME:
                g = s.choose()
            else:
                if s.rows() == 0:
                    if _W["root"] is None:
                        _W["root"] = _decision(s, k)
                    ids, feats = _W["root"]
                else:
                    ids, feats = _decision(s, k)
                logits = numpy_forward(params, feats) / temperature
                p = np.exp(logits - logits.max())
                p /= p.sum()
                act = 0 if teacher else int(np.argmax(p)) if greedy else int(rng.choice(len(p), p=p))
                g = int(ids[act])
                feats_pad = np.zeros((k, core.NB_ACTION_FEATURES), np.float32)
                feats_pad[:len(feats)] = feats
                traj.append((feats_pad, len(feats), act, float(np.log(p[act] + 1e-12)), steps,
                             float(feats[0, 7] * 6.0)))
            steps += 1
            if g == core.NONE or steps >= 15:
                steps = 15
                break
            if g == a or d.cls(g) == d.cls(a):
                break
            s.apply(g, d.feedback(g, a))
        out.append((traj, steps))
    return out


class Pool:
    def __init__(self, workers, *init):
        self.workers = workers
        if workers == 1:
            _init(*init)
            self.pool = None
        else:
            ctx = mp.get_context("fork") if sys.platform.startswith("linux") else mp.get_context("spawn")
            self.pool = ctx.Pool(workers, initializer=_init, initargs=init)

    def run(self, params, answers, temperature=1.0, greedy=False, chunk=32, teacher=False):
        if temperature <= 0 or chunk < 1:
            raise ValueError("temperature and chunk must be positive")
        jobs = [(params, answers[i:i + chunk], temperature, greedy, teacher) for i in range(0, len(answers), chunk)]
        res = map(_episodes, jobs) if self.pool is None else self.pool.imap(_episodes, jobs)
        return [e for part in res for e in part]

    def close(self):
        if self.pool:
            self.pool.close()
            self.pool.join()


def batch_from(episodes, k):
    feats, counts, acts, logp, adv, ret = [], [], [], [], [], []
    for traj, steps in episodes:
        total = steps + (FAIL_PENALTY if steps > 6 else 0.0)
        for f, c, a, lp, t, base in traj:
            g = -(total - t)  # 从这次决策起的回报（剩余猜测次数取负）
            feats.append(f)
            counts.append(c)
            acts.append(a)
            logp.append(lp)
            ret.append(g)
            adv.append(g + base)  # 基线：E4 估计的剩余步数
    if not feats:
        return None
    return {k_: torch.tensor(np.array(v), dtype=torch.float32 if k_ not in ("counts", "acts") else torch.long)
            for k_, v in dict(feats=feats, counts=counts, acts=acts, logp=logp, adv=adv, ret=ret).items()}


def real_rows(b) -> np.ndarray:
    """去掉补齐用的空动作，只用真实动作的特征计算标准化参数。"""
    k = b["feats"].shape[1]
    mask = (torch.arange(k, device=b["counts"].device)[None, :] < b["counts"][:, None]).reshape(-1)
    return b["feats"].reshape(-1, core.NB_ACTION_FEATURES)[mask].cpu().numpy()


def masked_logits(model: MLP, feats: torch.Tensor, counts: torch.Tensor) -> torch.Tensor:
    b, k, f = feats.shape
    logits = model(feats.reshape(b * k, f)).reshape(b, k)
    mask = torch.arange(k, device=counts.device)[None, :] < counts[:, None]
    return logits.masked_fill(~mask, -1e9)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--len", type=int, default=10)
    ap.add_argument("--k", type=int, default=12, help="候选动作数（与 C 端 top_k 一致）")
    ap.add_argument("--rounds", type=int, default=12)
    ap.add_argument("--episodes", type=int, default=1500)
    ap.add_argument("--eval", type=int, default=3000)
    ap.add_argument("--bc-episodes", type=int, default=2000, help="行为克隆（模仿 E4）的局数，0 = 从零开始")
    ap.add_argument("--lr", type=float, default=1e-3)
    ap.add_argument("--clip", type=float, default=0.2)
    ap.add_argument("--entropy", type=float, default=0.01)
    ap.add_argument("--epochs", type=int, default=4)
    ap.add_argument("--workers", type=int, default=0)
    ap.add_argument("--seed", type=int, default=31)
    ap.add_argument("--bc-epochs", type=int, default=60)
    ap.add_argument("--device", choices=("auto", "cpu", "mps"), default="auto")
    args = ap.parse_args(argv)
    runtime.positive(ap, args, ("k", "episodes", "eval", "epochs", "bc_epochs"))
    if args.rounds < 0 or args.bc_episodes < 0 or not (args.rounds or args.bc_episodes) or args.lr <= 0:
        ap.error("need a positive training stage and learning rate")
    device = runtime.configure(args.seed, args.device)
    d = core.Dict.get(args.len)
    rng = np.random.default_rng(args.seed)
    eval_ans, pool_ans = runtime.answer_split(d, args.eval, args.seed, args.episodes * max(1, args.rounds) * 2 + args.bc_episodes)
    value_path = core.DATA / f"value{args.len}.bin"
    curve_path = core.DATA / f"curve{args.len}.txt"
    use_book = (core.DATA / f"book{args.len}.bin").exists()
    value = core.Model(value_path) if value_path.exists() else None
    curve = core.load_curve(curve_path)
    final = core.DATA / f"policy{args.len}.bin"
    tmp = core.DATA / f"policy{args.len}.tmp.bin"
    workers = runtime.workers(args.workers)
    pool = Pool(workers, args.len, args.k, str(value_path) if value else None, str(curve_path) if curve else None,
                use_book, args.seed)

    def bench(strategy, policy=None):
        cfg = core.Config(args.len, strategy, threads=workers, use_book=use_book, book_moves=False, value=value, curve=curve,
                          policy=policy, top_k=args.k)
        return core.bench(d, cfg, eval_ans)

    t0 = time.time()
    base = bench("expected")
    print(f"基线 E4：平均 {base['avg']:.4f} 步，最坏 {base['worst']}（{time.time() - t0:.0f} 秒）")
    report = {"len": args.len, "args": vars(args), "device": str(device), "split": "equivalence-class-disjoint", "dict_hash": f"{d.hash:016x}", "validation_games": len(eval_ans), "baseline": {k: v for k, v in base.items() if k != "steps"},
              "bc": None, "rounds": []}

    model = MLP(core.NB_ACTION_FEATURES, (32, 32)).to(device)
    opt = torch.optim.Adam(model.parameters(), lr=args.lr)

    # 行为克隆：先采一批局面，标签为 E4 的选择（动作 0）
    if args.bc_episodes > 0:
        t0 = time.time()
        init_params = to_numpy_params(model)
        eps = pool.run(init_params, pool_ans[rng.choice(len(pool_ans), min(args.bc_episodes, len(pool_ans)), replace=False)], greedy=True, teacher=True)
        b = batch_from(eps, args.k)
        model.set_normalization(real_rows(b))
        b = {name: tensor.to(device) for name, tensor in b.items()}
        for _ in range(args.bc_epochs):
            logits = masked_logits(model, b["feats"], b["counts"])
            loss = torch.nn.functional.cross_entropy(logits, torch.zeros(len(logits), dtype=torch.long, device=device))
            opt.zero_grad()
            loss.backward()
            opt.step()
        save_mlp(model, tmp)
        res = bench("policy", core.Model(tmp))
        print(f"行为克隆（模仿 E4）：{len(b['acts'])} 个决策，交叉熵 {float(loss.detach()):.4f}；ML-3 平均 {res['avg']:.4f} 步，"
              f"最坏 {res['worst']}（{time.time() - t0:.0f} 秒）")
        report["bc"] = {"decisions": int(len(b["acts"])), "loss": float(loss.detach()),
                        "bench": {k: v for k, v in res.items() if k != "steps"}}
        best = res["avg"]
        tmp.replace(final)
    else:
        best = float("inf")
        first = True

    for r in range(args.rounds):
        t0 = time.time()
        params = to_numpy_params(model)
        answers = pool_ans[rng.choice(len(pool_ans), min(args.episodes, len(pool_ans)), replace=False)]
        eps = pool.run(params, answers, temperature=1.0)
        b = batch_from(eps, args.k)
        if b is None:
            continue
        if args.bc_episodes <= 0 and first:
            model.set_normalization(real_rows(b))
            first = False
        b = {name: tensor.to(device) for name, tensor in b.items()}
        adv = (b["adv"] - b["adv"].mean()) / (b["adv"].std(unbiased=False) + 1e-6)
        for _ in range(args.epochs):
            perm_t = torch.randperm(len(adv), device=adv.device)
            for i in range(0, len(adv), 256):
                j = perm_t[i:i + 256]
                logits = masked_logits(model, b["feats"][j], b["counts"][j])
                logp_all = torch.log_softmax(logits, -1)
                logp = logp_all.gather(1, b["acts"][j][:, None]).squeeze(1)
                ratio = torch.exp(logp - b["logp"][j])
                l1 = ratio * adv[j]
                l2 = torch.clamp(ratio, 1 - args.clip, 1 + args.clip) * adv[j]
                ent = -(logp_all.exp() * logp_all).masked_fill(logits < -1e8, 0).sum(-1).mean()
                loss = -torch.min(l1, l2).mean() - args.entropy * ent
                opt.zero_grad()
                loss.backward()
                opt.step()
        save_mlp(model, tmp)
        res = bench("policy", core.Model(tmp))
        train_avg = float(np.mean([st for _, st in eps]))
        improved = res["avg"] < best - 1e-9
        if improved:
            best = res["avg"]
            tmp.replace(final)
        print(f"第 {r + 1} 轮：{len(answers)} 局（采样平均 {train_avg:.3f} 步，{len(adv)} 个决策）；"
              f"ML-3 贪心平均 {res['avg']:.4f} 步，最坏 {res['worst']}{'  ★ 保存' if improved else ''}"
              f"（{time.time() - t0:.0f} 秒）")
        report["rounds"].append({"episodes": int(len(answers)), "decisions": int(len(adv)), "sample_avg": train_avg,
                                 "bench": {k: v for k, v in res.items() if k != "steps"}, "saved": improved})
    pool.close()
    if tmp.exists():
        tmp.unlink()
    report["best_avg"] = best
    DOCS.mkdir(parents=True, exist_ok=True)
    report["improved_over_baseline"] = best < base["avg"]
    runtime.write_report(DOCS / f"ml3_policy{args.len}.json", report)
    print(f"最佳 ML-3：平均 {best:.4f} 步（基线 E4 {base['avg']:.4f}），模型 {final}")


if __name__ == "__main__":
    main()
