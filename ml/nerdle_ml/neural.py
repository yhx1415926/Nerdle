"""ML-4：纯神经猜测器（对照实验）——决策时不枚举题库、不做候选过滤。

模型：小型 Transformer（仅解码器）。输入是历史猜测的 (字符, 颜色) 序列，输出逐字符生成下一个等式。
解码时用“语法掩码”保证格式合法（只有一个 =、无前导零、左侧无单独的 0、运算符不相邻、右侧只有数字），
束搜索得到若干候选，取第一个算术上成立的（nb_check，只是规则检查，不是枚举）。
训练：① 模仿 E4 的选择（行为克隆）；② 可选的自对弈强化（REINFORCE，奖励 = −步数）。

它回答的问题是：“不枚举、不算熵，网络自己能学到什么程度？”与 E3/E4/ML-2 的差距就是枚举 + 信息论带来的收益。

用法：./script/py.sh python -m nerdle_ml.neural --len 8 --games 12000 --epochs 12
输出：ml/models/neuralN.pt 与 docs/data/ml4_neuralN.json
"""

from __future__ import annotations

import argparse
import json
import math
import multiprocessing as mp
import os
import sys
import time

import numpy as np
import torch
from torch import nn

from . import core, runtime

DOCS = core.ROOT / "docs" / "data"
MODELS = core.ROOT / "ml" / "models"
N_SYM = 15
SEP, PAD = 45, 61
GUESS0 = 46  # 生成部分的 token：46 + 符号
EQ = 14
MAX_ROWS = 6


# ---------------------------------------------------------------- 数据：模仿 E4

_W: dict = {}


def _init(length):
    d = core.Dict.get(length)
    cfg = core.Config(length, "expected", threads=1, use_book=True, book_moves=True,
                      curve=core.load_curve(core.DATA / f"curve{length}.txt"))
    _W.update(d=d, s=core.Solver(d, cfg))


def _collect(answers):
    d: core.Dict = _W["d"]
    s: core.Solver = _W["s"]
    out = []
    for a in answers:
        a = int(a)
        s.reset(a)
        hist = []
        for _ in range(8):
            g = s.choose()
            out.append((list(hist), d.syms(g)))
            if g == a or d.cls(g) == d.cls(a):
                break
            fb = d.feedback(g, a)
            hist.append((d.syms(g), fb_colors(fb, d.len)))
            s.apply(g, fb)
    return out


def fb_colors(fb: int, length: int) -> list[int]:
    out = []
    for _ in range(length):
        out.append(fb % 3)
        fb //= 3
    return out


def collect(length: int, answers: np.ndarray, workers: int) -> list:
    ctx = mp.get_context("fork") if sys.platform.startswith("linux") else mp.get_context("spawn")
    parts = [answers[i:i + 64] for i in range(0, len(answers), 64)]
    with ctx.Pool(workers, initializer=_init, initargs=(length,)) as pool:
        res = pool.map(_collect, parts)
    return [x for r in res for x in r]


# ---------------------------------------------------------------- 模型

def encode_history(hist, length: int):
    """历史 → token、行号、位置。"""
    toks, rows, pos = [], [], []
    for r, (syms, cols) in enumerate(hist[-MAX_ROWS:]):
        for i in range(length):
            toks.append(syms[i] * 3 + cols[i])
            rows.append(r)
            pos.append(i)
    toks.append(SEP)
    rows.append(MAX_ROWS)
    pos.append(0)
    return toks, rows, pos


class Guesser(nn.Module):
    def __init__(self, length: int, d: int = 128, layers: int = 3, heads: int = 4):
        super().__init__()
        self.length = length
        self.tok = nn.Embedding(62, d)
        self.row = nn.Embedding(MAX_ROWS + 1, d)
        self.pos = nn.Embedding(length + 1, d)
        layer = nn.TransformerEncoderLayer(d, heads, 2 * d, dropout=0.0, batch_first=True, norm_first=True)
        self.body = nn.TransformerEncoder(layer, layers, enable_nested_tensor=False)
        self.head = nn.Linear(d, N_SYM)

    def forward(self, toks, rows, pos, pad_mask):
        x = self.tok(toks) + self.row(rows) + self.pos(pos)
        n = toks.shape[1]
        causal = torch.triu(torch.ones(n, n, dtype=torch.bool, device=toks.device), 1)
        h = self.body(x, mask=causal, src_key_padding_mask=pad_mask)
        return self.head(h)


def make_batch(items, length: int, device):
    """items：(历史, 目标等式)。序列 = 历史 + SEP + 目标前 len-1 个符号；在 SEP 及其后的位置预测目标。"""
    seqs = []
    for hist, target in items:
        t, r, p = encode_history(hist, length)
        start = len(t) - 1  # SEP 的位置
        t = t + [GUESS0 + s for s in target[:-1]]
        r = r + [MAX_ROWS] * (length - 1)
        p = p + list(range(1, length))
        seqs.append((t, r, p, start, target))
    n = max(len(s[0]) for s in seqs)
    B = len(seqs)
    toks = torch.full((B, n), PAD, dtype=torch.long)
    rows = torch.zeros((B, n), dtype=torch.long)
    pos = torch.zeros((B, n), dtype=torch.long)
    pad = torch.ones((B, n), dtype=torch.bool)
    idx = torch.zeros((B, length), dtype=torch.long)
    tgt = torch.zeros((B, length), dtype=torch.long)
    for b, (t, r, p, start, target) in enumerate(seqs):
        L = len(t)
        toks[b, :L] = torch.tensor(t)
        rows[b, :L] = torch.tensor(r)
        pos[b, :L] = torch.tensor(p)
        pad[b, :L] = False
        idx[b] = torch.arange(start, start + length)
        tgt[b] = torch.tensor(target)
    return toks.to(device), rows.to(device), pos.to(device), pad.to(device), idx.to(device), tgt.to(device)


# ---------------------------------------------------------------- 语法掩码与束搜索

def allowed(prefix: list[int], length: int) -> list[int]:
    """给定已生成的前缀，返回下一个位置允许的符号（只保证格式，不保证等式成立）。"""
    i = len(prefix)
    rem = length - i  # 包括当前位置在内还剩几个
    eq_pos = prefix.index(EQ) if EQ in prefix else -1
    ok = []
    if eq_pos >= 0:  # 右侧：只能是数字；以 0 开头则只能是单独的 0
        rhs = prefix[eq_pos + 1:]
        if rhs and rhs[0] == 0:
            return []
        for s in range(10):
            if s == 0 and not rhs and rem > 1:
                continue
            ok.append(s)
        return ok
    prev = prefix[-1] if prefix else None
    # 当前数字（左侧）
    num = []
    for s in reversed(prefix):
        if s > 9:
            break
        num.insert(0, s)
    has_op = any(10 <= s <= 13 for s in prefix)
    for s in range(N_SYM):
        if s <= 9:
            if not num and s == 0:
                continue  # 左侧数字不能以 0 开头（也不能是单独的 0）
            # 放下这个数字后还要能补齐：已有运算符时至少“= 数字”，否则至少“运算符 数字 = 数字”
            if rem < (3 if has_op else 5):
                continue
            ok.append(s)
        elif s < EQ:
            if prev is None or prev > 9 or rem < 4:
                continue  # 运算符前需要数字，后面至少还要“数字 = 数字”
            ok.append(s)
        else:  # '='
            if prev is None or prev > 9 or not has_op or rem < 2:
                continue
            ok.append(s)
    return ok


@torch.no_grad()
def beam(model: Guesser, hist, length: int, width: int, device) -> list[tuple[float, list[int]]]:
    t, r, p = encode_history(hist, length)
    beams = [(0.0, [])]
    for step in range(length):
        seqs_t, seqs_r, seqs_p = [], [], []
        for _, pre in beams:
            seqs_t.append(t + [GUESS0 + s for s in pre])
            seqs_r.append(r + [MAX_ROWS] * len(pre))
            seqs_p.append(p + list(range(1, len(pre) + 1)))
        toks = torch.tensor(seqs_t, device=device)
        rows = torch.tensor(seqs_r, device=device)
        pos = torch.tensor(seqs_p, device=device)
        pad = torch.zeros_like(toks, dtype=torch.bool)
        logp = torch.log_softmax(model(toks, rows, pos, pad)[:, -1], -1).cpu().numpy()
        cand = []
        for b, (score, pre) in enumerate(beams):
            for s in allowed(pre, length):
                cand.append((score + float(logp[b, s]), pre + [s]))
        if not cand:
            break
        cand.sort(key=lambda x: -x[0])
        beams = cand[:width]
    return [b for b in beams if len(b[1]) == length]


def valid(d: core.Dict, syms: list[int]) -> bool:
    import ctypes as C
    arr = (C.c_uint8 * d.len)(*syms)
    return core.lib.nb_check(arr, d.len, 0, None, None) == 0


def play(model: Guesser, d: core.Dict, answer: int, width: int, device, max_steps: int = 10) -> int:
    a_syms = d.syms(answer)
    a_cls = d.cls(answer)
    hist, tried = [], set()
    for step in range(1, max_steps + 1):
        guess = None
        for _, syms in beam(model, hist, d.len, width, device):
            if tuple(syms) not in tried and valid(d, syms):
                guess = syms
                break
        if guess is None:
            return max_steps + 1
        tried.add(tuple(guess))
        g = d.find(core.syms_to_str(guess))
        if guess == a_syms or (g >= 0 and d.cls(g) == a_cls):
            return step
        import ctypes as C
        ga = (C.c_uint8 * d.len)(*guess)
        aa = (C.c_uint8 * d.len)(*a_syms)
        fb = int(core.lib.nb_feedback(ga, aa, d.len))
        hist.append((guess, fb_colors(fb, d.len)))
    return max_steps + 1


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--len", type=int, default=8)
    ap.add_argument("--games", type=int, default=12000, help="模仿学习用的老师（E4）对局数")
    ap.add_argument("--epochs", type=int, default=12)
    ap.add_argument("--eval", type=int, default=500)
    ap.add_argument("--beam", type=int, default=24)
    ap.add_argument("--rl-rounds", type=int, default=0, help="模仿之后的 REINFORCE 轮数（每轮 --rl-games 局）")
    ap.add_argument("--rl-games", type=int, default=256)
    ap.add_argument("--workers", type=int, default=0)
    ap.add_argument("--seed", type=int, default=41)
    ap.add_argument("--device", choices=("auto", "cpu", "mps"), default="auto")
    args = ap.parse_args(argv)
    runtime.positive(ap, args, ("games", "epochs", "eval", "beam", "rl_games"))
    if args.rl_rounds < 0:
        ap.error("--rl-rounds must be nonnegative")
    device = runtime.configure(args.seed, args.device)
    d = core.Dict.get(args.len)
    rng = np.random.default_rng(args.seed)
    eval_ans, pool = runtime.answer_split(d, args.eval, args.seed, args.games + args.rl_games * args.rl_rounds)
    workers = runtime.workers(args.workers)

    t0 = time.time()
    data = collect(args.len, pool[:min(args.games, len(pool))], workers)
    print(f"收集老师（E4）的决策 {len(data)} 条（{time.time() - t0:.0f} 秒）；设备 {device}")
    model = Guesser(args.len).to(device)
    opt = torch.optim.AdamW(model.parameters(), lr=3e-4, weight_decay=1e-4)
    report = {"len": args.len, "args": vars(args), "device": str(device), "split": "equivalence-class-disjoint", "dict_hash": f"{d.hash:016x}", "validation_games": len(eval_ans), "epochs": [], "rl": []}
    bs = 256
    for ep in range(args.epochs):
        t0 = time.time()
        order = rng.permutation(len(data))
        total, correct, count = 0.0, 0, 0
        model.train()
        for i in range(0, len(order), bs):
            batch = [data[j] for j in order[i:i + bs]]
            toks, rows, pos, pad, idx, tgt = make_batch(batch, args.len, device)
            logits = model(toks, rows, pos, pad)
            sel = logits.gather(1, idx[:, :, None].expand(-1, -1, N_SYM))
            loss = nn.functional.cross_entropy(sel.reshape(-1, N_SYM), tgt.reshape(-1))
            opt.zero_grad()
            loss.backward()
            nn.utils.clip_grad_norm_(model.parameters(), 1.0)
            opt.step()
            total += float(loss.detach()) * len(batch)
            correct += int((sel.argmax(-1) == tgt).all(-1).sum())
            count += len(batch)
        print(f"第 {ep + 1} 轮模仿：损失 {total / count:.4f}，整式与老师一致 {100 * correct / count:.1f}%（{time.time() - t0:.0f} 秒）")
        report["epochs"].append({"loss": total / count, "exact_match": correct / count})

    def evaluate(n):
        model.eval()
        steps = [play(model, d, int(a), args.beam, device) for a in eval_ans[:n]]
        s = np.array(steps)
        solved = s <= 10
        return {"games": int(len(s)), "solve_rate_6": float((s <= 6).mean()),
                "avg_capped_7": float(np.minimum(s, 7).mean()), "avg_solved": float(s[solved].mean()) if solved.any() else None,
                "fails_6": int((s > 6).sum()), "unsolved_10": int((~solved).sum()),
                "hist": [int((s == k).sum()) for k in range(1, 12)]}

    t0 = time.time()
    ev = evaluate(args.eval)
    print(f"ML-4（仅模仿）：{ev['games']} 题，解出部分平均 {ev['avg_solved']} 步，超过 6 步 {ev['fails_6']}，"
          f"10 步内未解出 {ev['unsolved_10']}（{time.time() - t0:.0f} 秒）")
    report["imitation_eval"] = ev

    # 可选：REINFORCE 微调（从束搜索第一合法解改为按概率采样，奖励 = −步数）
    for r in range(args.rl_rounds):
        t0 = time.time()
        model.train()
        logps, rewards = [], []
        for a in pool[rng.choice(len(pool), min(args.rl_games, len(pool)), replace=False)]:
            a = int(a)
            a_syms, hist, ep_logp, steps = d.syms(a), [], [], 0
            for steps in range(1, 11):
                t, rr, pp = encode_history(hist, args.len)
                pre, lp = [], 0.0
                for _ in range(args.len):
                    toks = torch.tensor([t + [GUESS0 + s for s in pre]], device=device)
                    rows_t = torch.tensor([rr + [MAX_ROWS] * len(pre)], device=device)
                    pos_t = torch.tensor([pp + list(range(1, len(pre) + 1))], device=device)
                    logits = model(toks, rows_t, pos_t, torch.zeros_like(toks, dtype=torch.bool))[0, -1]
                    mask = torch.full((N_SYM,), -1e9, device=device)
                    ok = allowed(pre, args.len)
                    if not ok:
                        break
                    mask[ok] = 0
                    dist = torch.distributions.Categorical(logits=logits + mask)
                    s = dist.sample()
                    lp = lp + dist.log_prob(s)
                    pre.append(int(s))
                ep_logp.append(lp)
                if len(pre) != args.len or not valid(d, pre):
                    continue  # 不成立的等式浪费一步
                g = d.find(core.syms_to_str(pre))
                if pre == a_syms or (g >= 0 and d.cls(g) == d.cls(a)):
                    break
                import ctypes as C
                fb = int(core.lib.nb_feedback((C.c_uint8 * args.len)(*pre), (C.c_uint8 * args.len)(*a_syms), args.len))
                hist.append((pre, fb_colors(fb, args.len)))
            logps.append(torch.stack([x if torch.is_tensor(x) else torch.tensor(x, device=device) for x in ep_logp]).sum())
            rewards.append(-float(steps))
        rw = torch.tensor(rewards, device=device)
        adv = (rw - rw.mean()) / (rw.std(unbiased=False) + 1e-6)
        loss = -(torch.stack(logps) * adv).mean()
        opt.zero_grad()
        loss.backward()
        nn.utils.clip_grad_norm_(model.parameters(), 1.0)
        opt.step()
        print(f"REINFORCE 第 {r + 1} 轮：采样平均 {-rw.mean():.3f} 步（{time.time() - t0:.0f} 秒）")
        report["rl"].append({"sample_avg": float(-rw.mean())})
    if args.rl_rounds:
        ev = evaluate(args.eval)
        print(f"ML-4（模仿 + 强化）：解出部分平均 {ev['avg_solved']} 步，超过 6 步 {ev['fails_6']}，未解出 {ev['unsolved_10']}")
        report["rl_eval"] = ev

    MODELS.mkdir(parents=True, exist_ok=True)
    checkpoint = {"format": "nerdle-neural-v1", "length": args.len, "seed": args.seed,
                  "architecture": {"d": 128, "layers": 3, "heads": 4},
                  "state_dict": {name: value.detach().cpu() for name, value in model.state_dict().items()}}
    torch.save(checkpoint, MODELS / f"neural{args.len}.pt")
    DOCS.mkdir(parents=True, exist_ok=True)
    runtime.write_report(DOCS / f"ml4_neural{args.len}.json", report)
    print(f"模型 ml/models/neural{args.len}.pt；报告 docs/data/ml4_neural{args.len}.json")


if __name__ == "__main__":
    main()
