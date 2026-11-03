"""在同一组题目上比较全部方案（枚举类 E1–E8 与 ML-1/2/3，可选 ML-4），写出 JSON 与 Markdown 表。

两种条件：
  带开局库  —— 终端版的默认设置（E4/E5/ML-2/ML-3 的前两手走开局库）；
  不带开局库 —— 每一步都由策略自己算（只借用开局库的探测池），更能看出算法本身的差别。

用法：./script/py.sh python -m nerdle_ml.evaluate --len 10 --sample 10000
输出：docs/data/ml_benchN.json、docs/data/ml_benchN.md
"""

from __future__ import annotations

import argparse
import json
import time

import numpy as np

from . import core, runtime

DOCS = core.ROOT / "docs" / "data"
TITLES = {
    "random": "E1 随机一致候选", "freq": "E2 位置频率", "entropy": "E3 最大熵", "entropy-hard": "E3' 最大熵·仅候选",
    "expected": "E4 期望步数", "lookahead": "E5 两步前瞻", "minimax": "E8 最大桶最小",
    "value": "ML-2 价值网络", "policy": "ML-3 策略网络",
}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--len", type=int, default=10)
    ap.add_argument("--sample", type=int, default=10000, help="0 = 全部")
    ap.add_argument("--seed", type=int, default=2026)
    ap.add_argument("--strategies", default="random,freq,entropy,entropy-hard,expected,lookahead,minimax,value,policy")
    ap.add_argument("--lookahead-sample", type=int, default=2000, help="E5 较慢，用较小的子集")
    ap.add_argument("--threads", type=int, default=4)
    args = ap.parse_args(argv)

    d = core.Dict.get(args.len)
    answers = d.sample(0, args.seed) if args.sample == 0 else runtime.heldout_answers(d, args.sample, args.seed)
    curve = core.load_curve(core.DATA / f"curve{args.len}.txt")
    value_p, policy_p = core.DATA / f"value{args.len}.bin", core.DATA / f"policy{args.len}.bin"
    value = core.Model(value_p) if value_p.exists() else None
    policy = core.Model(policy_p) if policy_p.exists() else None
    has_book = (core.DATA / f"book{args.len}.bin").exists()
    rows = []
    for st in args.strategies.split(","):
        if st == "value" and value is None or st == "policy" and policy is None:
            print(f"{TITLES[st]}：没有模型文件，跳过")
            continue
        sub = answers[:args.lookahead_sample] if st == "lookahead" and args.lookahead_sample else answers
        for book_moves in ([True, False] if has_book and st in ("expected", "lookahead", "value", "policy") else [False]):
            cfg = core.Config(args.len, st, threads=args.threads, use_book=has_book, book_moves=book_moves, curve=curve, value=value,
                              policy=policy, top_k=12 if st == "policy" else None)
            t0 = time.time()
            r = core.bench(d, cfg, sub)
            r.pop("steps")
            r.update(title=TITLES[st], book_moves=book_moves, wall_s=time.time() - t0, curve=curve is not None)
            rows.append(r)
            print(f"{TITLES[st]:<18}{'（开局库）' if book_moves else '          '} 平均 {r['avg']:.4f}  最坏 {r['worst']}  "
                  f"失败 {r['fails']}  {r['ms_per_game']:.2f} 毫秒/局  [{r['games']} 题]")
    DOCS.mkdir(parents=True, exist_ok=True)
    out = {"len": args.len, "population": "all-equations-including-training" if args.sample == 0 else "reserved-test-classes",
           "sample": int(len(answers)), "seed": args.seed, "dict_size": int(d.size), "results": rows}
    (DOCS / f"ml_bench{args.len}.json").write_text(json.dumps(out, ensure_ascii=False, indent=1))
    lines = [f"| 方案 | 开局库 | 题数 | 平均步数 | 最坏 | 超过 6 步 | 1 | 2 | 3 | 4 | 5 | 6 | 毫秒/局 |",
             "|---|---|---|---|---|---|---|---|---|---|---|---|---|"]
    for r in rows:
        h = r["hist"]
        lines.append(f"| {r['title']} | {'是' if r['book_moves'] else '否'} | {r['games']} | {r['avg']:.4f} | {r['worst']} | "
                     f"{r['fails']} | " + " | ".join(str(h[k]) for k in range(1, 7)) + f" | {r['ms_per_game']:.2f} |")
    (DOCS / f"ml_bench{args.len}.md").write_text("\n".join(lines) + "\n")
    print(f"已写入 docs/data/ml_bench{args.len}.json 与 .md")


if __name__ == "__main__":
    main()
