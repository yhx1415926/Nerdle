"""为 Manim 场景准备数据（全部来自 C 核心与基准结果，不在场景里写死数字）。

用法：./script/py.sh python manim/prepare_data.py
输出：manim/data/*.json（另外会调用终端版导出一局 10 格回放）
"""

from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "ml"))
from nerdle_ml import core  # noqa: E402

OUT = ROOT / "manim" / "data"
DOCS = ROOT / "docs" / "data"


def dict_stats():
    stats = {"lengths": {}}
    for L in range(5, 11):
        d = core.Dict.get(L)
        n_cls = int(core.lib.nb_dict_class_count(d.ptr))
        eq_pos = np.zeros(L, dtype=np.int64)
        if L in (8, 10):
            for i in range(d.size):
                eq_pos[d.syms(i).index(14)] += 1
        stats["lengths"][str(L)] = {"equations": int(d.size), "classes": n_cls,
                                    "eq_position": eq_pos.tolist() if L in (8, 10) else None}
    return stats


def describe(d: core.Dict, eq: str) -> dict | None:
    g = d.find(eq)
    if g < 0:
        return None
    st = core.guess_stats(d, g)
    return {"guess": eq, "entropy": st.entropy, "expected_rest": st.expected_rest, "max_bucket": int(st.max_bucket),
            "buckets": int(st.buckets), "sizes_top": core.bucket_sizes(d, g)[:80].tolist()}


def openers():
    """每个长度：开局库的第 1 手（好开局）与随机抽样中熵最小的等式（差开局）。"""
    out = {}
    for L in (8, 10):
        d = core.Dict.get(L)
        book = core.DATA / f"book{L}.bin"
        good = None
        if book.exists():
            b = core.Book(book, d)  # 保持引用，避免被提前释放
            good = d.eq(int(core.lib.nb_book_first(b.ptr)))
        rng = np.random.default_rng(3)
        probe = d.sample(min(d.size, 20000), 1)
        worst = min((core.guess_stats(d, int(g), probe).entropy, int(g)) for g in rng.choice(d.size, 400, replace=False))
        out[str(L)] = {"good": describe(d, good) if good else None, "bad": describe(d, d.eq(worst[1]))}
    return out


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    (OUT / "dict_stats.json").write_text(json.dumps(dict_stats(), ensure_ascii=False, indent=1))
    print("dict_stats.json")
    (OUT / "openers.json").write_text(json.dumps(openers(), ensure_ascii=False, indent=1))
    print("openers.json")
    nerdle = ROOT / "terminal" / "nerdle"
    if nerdle.exists():
        subprocess.run([str(nerdle), "--batch", "replay", "--len", "10", "--strategy", "expected", "--answer",
                        "12+35-7=40", "--top", "6", "--out", str(OUT / "replay10.json")], check=False)
        subprocess.run([str(nerdle), "--batch", "replay", "--len", "8", "--strategy", "entropy", "--answer",
                        "12+34=46", "--top", "6", "--out", str(OUT / "replay8.json")], check=False)
    for name in ("bench8.json", "bench10.json", "ml1_curve10.json", "ml1_curve8.json", "ml2_value10.json",
                 "ml2_value8.json", "ml3_policy10.json", "ml_bench10.json", "ml_bench8.json"):
        src = DOCS / name
        if src.exists():
            (OUT / name).write_text(src.read_text())
            print(name)


if __name__ == "__main__":
    main()
