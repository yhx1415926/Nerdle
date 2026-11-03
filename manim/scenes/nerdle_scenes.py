"""Nerdle 算法讲解动画（3Blue1Brown 的 ManimGL）。

渲染（在 manim/ 目录下，或用 script/render_manim.sh）：
    manimgl scenes/nerdle_scenes.py RulesScene -w -l
场景：RulesScene、DictionaryScene、InformationScene、ReplayScene、ExpectedScoreScene、LearningScene、ComputerUseScene
不依赖 LaTeX：公式用 Text + Unicode。所有数字来自 manim/data/*.json（由 manim/prepare_data.py 从 C 核心导出）。
"""

from __future__ import annotations

import json
import math
import sys
from pathlib import Path

from manimlib import *  # noqa: F401,F403

DATA = Path(__file__).resolve().parents[1] / "data"
FONT = "PingFang SC" if sys.platform == "darwin" else "Noto Sans CJK SC"
C_GREEN, C_PURPLE, C_BLACK = "#398874", "#820458", "#3A3A3C"
C_EMPTY, C_TEXT, C_DIM, C_BAR, C_HIT = "#2A2A30", "#F2F2F2", "#8C8C96", "#6E7BD9", "#E8B04B"
COLORS = {"g": C_GREEN, "p": C_PURPLE, "b": C_BLACK}
SYMS = {"*": "×", "/": "÷", "-": "−"}


def load(name, default=None):
    p = DATA / name
    return json.loads(p.read_text()) if p.exists() else default


def T(text, size=32, color=C_TEXT, **kw):
    return Text(text, font=FONT, font_size=size, color=color, **kw)


def feedback(guess: str, answer: str) -> str:
    """与 C 核心相同的规则：先标绿，再按答案里剩余的个数标紫。"""
    col = ["b"] * len(guess)
    rest = {}
    for i, (g, a) in enumerate(zip(guess, answer)):
        if g == a:
            col[i] = "g"
        else:
            rest[a] = rest.get(a, 0) + 1
    for i, g in enumerate(guess):
        if col[i] != "g" and rest.get(g, 0) > 0:
            col[i] = "p"
            rest[g] -= 1
    return "".join(col)


def tile(ch: str, color=C_EMPTY, size=0.62):
    sq = Square(side_length=size).set_fill(color, opacity=1).set_stroke(width=0)
    t = T(SYMS.get(ch, ch), int(size * 52), C_TEXT).move_to(sq)
    return VGroup(sq, t)


def tile_row(eq: str, colors: str | None = None, size=0.62, buff=0.08):
    row = VGroup(*[tile(c, COLORS[colors[i]] if colors else C_EMPTY, size) for i, c in enumerate(eq)])
    return row.arrange(RIGHT, buff=buff)


def color_row(scene, row, colors, run_time=0.12):
    for i, c in enumerate(colors):
        scene.play(row[i][0].animate.set_fill(COLORS[c]), run_time=run_time)


def axis_labels(axes, xs, ys, x0=0, y0=0, size=18, fmt="{:g}"):
    """手工坐标刻度（只用 Text，不依赖 LaTeX）。x0、y0 为坐标轴的起点。"""
    g = VGroup()
    for x in xs:
        g.add(T(fmt.format(x), size, C_DIM).next_to(axes.c2p(x, y0), DOWN, buff=0.12))
    for y in ys:
        g.add(T(fmt.format(y), size, C_DIM).next_to(axes.c2p(x0, y), LEFT, buff=0.12))
    return g


def bars(values, width=5.5, height=2.6, color=C_BAR, log=True, hit=None):
    """按值画柱状图（对数高度），hit 为高亮的值。"""
    n = max(1, len(values))
    top = math.log2(values[0] + 1) if log else values[0]
    w = width / n
    group = VGroup()
    marked = False
    for i, v in enumerate(values):
        h = (math.log2(v + 1) / top if log else v / top) * height if top else 0
        r = Rectangle(width=w * 0.85, height=max(h, 0.01))
        c = color
        if hit is not None and v == hit and not marked:
            c, marked = C_HIT, True
        r.set_fill(c, opacity=1).set_stroke(width=0)
        r.move_to([i * w, h / 2, 0])
        group.add(r)
    return group


class RulesScene(Scene):
    def construct(self):
        title = T("Nerdle：猜一个 10 格的等式", 46).to_edge(UP)
        self.play(Write(title))
        answer, guess = "12+35-7=40", "12+34+5=51"
        row = tile_row(guess).shift(UP * 1.2)
        self.play(LaggedStartMap(FadeIn, row, lag_ratio=0.06))
        self.wait(0.5)
        fb = feedback(guess, answer)
        color_row(self, row, fb)
        legend = VGroup(
            VGroup(tile("1", C_GREEN, 0.45), T("绿：字符和位置都对", 26)).arrange(RIGHT, buff=0.25),
            VGroup(tile("+", C_PURPLE, 0.45), T("紫：有这个字符，但位置不对", 26)).arrange(RIGHT, buff=0.25),
            VGroup(tile("5", C_BLACK, 0.45), T("黑：没有这个字符（或已经用完）", 26)).arrange(RIGHT, buff=0.25),
        ).arrange(DOWN, aligned_edge=LEFT, buff=0.22).next_to(row, DOWN, buff=0.6)
        self.play(LaggedStartMap(FadeIn, legend, lag_ratio=0.3))
        self.wait(1)
        rules = VGroup(*[T(s, 24, C_DIM) for s in [
            "· 6 次机会；每次猜测本身也必须是成立的等式",
            "· 数字 0–9 与 + − × ÷，恰好一个 =，先乘除后加减",
            "· 右边是非负整数；没有前导零，左边也不出现单独的 0",
            "· 与答案只差交换律（如 20+10=30 对 10+20=30）也算猜中",
        ]]).arrange(DOWN, aligned_edge=LEFT, buff=0.16).to_edge(DOWN, buff=0.5)
        self.play(FadeOut(legend), FadeIn(rules, shift=UP * 0.2))
        ans = tile_row(answer, "g" * 10).next_to(row, DOWN, buff=0.35)
        self.play(TransformFromCopy(row, ans))
        self.play(FlashAround(ans, color=C_GREEN))
        self.wait(2)


class DictionaryScene(Scene):
    def construct(self):
        stats = load("dict_stats.json", {"lengths": {}})
        L10 = stats["lengths"].get("10", {"equations": 1404041, "classes": 589898,
                                          "eq_position": [0, 0, 0, 0, 0, 19038, 290915, 673542, 420546, 0]})
        L8 = stats["lengths"].get("8", {"equations": 17723})
        title = T("题库从哪里来：把所有合法等式枚举出来", 40).to_edge(UP)
        self.play(Write(title))
        shape = T("左边：带运算符的表达式   =   右边：非负整数", 30).shift(UP * 2)
        self.play(FadeIn(shape))
        eqp = L10["eq_position"]
        items = [(i, eqp[i]) for i in range(len(eqp)) if eqp[i] > 0]
        top = max(v for _, v in items)
        chart = VGroup()
        for k, (i, v) in enumerate(items):
            h = 3.0 * v / top
            r = Rectangle(width=1.2, height=max(h, 0.02)).set_fill(C_BAR, 1).set_stroke(width=0)
            r.move_to([k * 1.8, h / 2, 0])
            lab = T(f"左 {i} 格 / 右 {9 - i} 格", 20, C_DIM).next_to(r, DOWN, buff=0.12)
            num = T(f"{v:,}", 22).next_to(r, UP, buff=0.08)
            chart.add(VGroup(r, lab, num))
        chart.move_to(DOWN * 0.6)
        for g in chart:
            self.play(GrowFromEdge(g[0], DOWN), FadeIn(g[1]), FadeIn(g[2]), run_time=0.6)
        vt = ValueTracker(0)
        anchor = DOWN * 3.3
        total = always_redraw(lambda: T(f"{int(vt.get_value()):,} 个 10 格等式", 44, C_HIT).move_to(anchor))
        self.add(total)
        self.play(vt.animate.set_value(L10["equations"]), run_time=1.5)
        total.clear_updaters()
        tot = total
        note = VGroup(
            T(f"经典 8 格只有 {L8['equations']:,} 个；交换律等价类 {L10['classes']:,} 个", 24, C_DIM),
            T("技巧：最后一个数不用枚举，按右边的值直接反解 —— 全部生成只需约 0.3 秒", 24, C_DIM),
        ).arrange(DOWN, buff=0.12).next_to(tot, UP, buff=0.25)
        self.play(FadeIn(note))
        bits = T(f"log₂ {L10['equations']:,} ≈ {math.log2(L10['equations']):.1f} bit：这就是一开始的“不确定性”", 28, C_GREEN)
        bits.next_to(shape, DOWN, buff=0.3)
        self.play(Write(bits))
        self.wait(2)


class InformationScene(Scene):
    def construct(self):
        op = load("openers.json", {})
        title = T("好的猜测 = 把候选切得更碎", 42).to_edge(UP)
        self.play(Write(title))
        f1 = T("一个反馈图案出现的概率是 p，看到它就得到 log₂(1/p) bit 信息", 26).shift(UP * 2.3)
        f2 = T("熵 H = Σ p · log₂(1/p)：一次猜测平均能得到的信息", 30, C_GREEN).next_to(f1, DOWN, buff=0.25)
        self.play(FadeIn(f1))
        self.play(Write(f2))
        L = "10" if "10" in op else "8"
        good, bad = op.get(L, {}).get("good"), op.get(L, {}).get("bad")
        panels = VGroup()
        for item, color in ((good, C_BAR), (bad, C_PURPLE)):
            if not item:
                continue
            b = bars(item["sizes_top"][:60], width=5.4, height=2.4, color=color)
            head = tile_row(item["guess"], size=0.36, buff=0.04)
            info = T(f"H = {item['entropy']:.2f} bit   {item['buckets']:,} 种反馈\n平均剩 {item['expected_rest']:.0f} 个候选，最大桶 {item['max_bucket']:,}",
                     20, C_DIM)
            panel = VGroup(head, b, info).arrange(DOWN, buff=0.25)
            panels.add(panel)
        panels.arrange(RIGHT, buff=1.0).to_edge(DOWN, buff=0.4)
        for p in panels:
            self.play(FadeIn(p[0]), run_time=0.5)
            self.play(LaggedStart(*[GrowFromEdge(r, DOWN) for r in p[1]], lag_ratio=0.01), run_time=1.5)
            self.play(FadeIn(p[2]))
        if len(panels) == 2:
            self.play(FlashAround(panels[0], color=C_GREEN))
        note = T("（横轴：按大小排序的反馈桶，前 60 个；纵轴：桶里的候选数，对数刻度）", 18, C_DIM).next_to(f2, DOWN, buff=0.2)
        self.play(FadeIn(note))
        self.wait(3)


class ReplayScene(Scene):
    replay_file = "replay10.json"

    def construct(self):
        rp = load(self.replay_file)
        if not rp:
            self.add(T("缺少回放数据：先运行 manim/prepare_data.py", 30))
            self.wait(2)
            return
        L = rp["len"]
        title = T(f"机器解题回放：{rp['strategy_title']}（{L} 格）", 38).to_edge(UP)
        self.play(Write(title))
        size = 0.5 if L >= 10 else 0.56
        rows = VGroup()
        y0 = 2.2
        log_total = math.log2(rp["dict_size"])
        meter_bg = Rectangle(width=0.5, height=5.0).set_stroke(C_DIM, 1).to_edge(RIGHT, buff=1.0).shift(DOWN * 0.3)
        meter = Rectangle(width=0.5, height=5.0).set_fill(C_BAR, 1).set_stroke(width=0).move_to(meter_bg)
        meter_label = T("剩余不确定性", 20, C_DIM).next_to(meter_bg, UP, buff=0.15)
        bits_txt = T(f"{log_total:.1f} bit", 24).next_to(meter_bg, DOWN, buff=0.15)
        self.play(FadeIn(meter_bg), FadeIn(meter), FadeIn(meter_label), FadeIn(bits_txt))
        info = VGroup()
        for k, st in enumerate(rp["steps"]):
            row = tile_row(st["guess"], size=size, buff=0.06).move_to([-2.2, y0 - k * 0.75, 0])
            self.play(LaggedStartMap(FadeIn, row, lag_ratio=0.03), run_time=0.6)
            color_row(self, row, st["feedback"] if not st["won"] else "g" * L, run_time=0.06)
            rows.add(row)
            after_bits = math.log2(max(1, st["candidates_after"])) if not st["won"] else 0.0
            new_h = 5.0 * after_bits / log_total
            target = Rectangle(width=0.5, height=max(new_h, 0.001)).set_fill(C_BAR, 1).set_stroke(width=0)
            target.align_to(meter_bg, DOWN).set_x(meter_bg.get_x())
            new_bits = T(f"{after_bits:.1f} bit", 24).move_to(bits_txt)
            line = T(f"候选 {st['candidates_before']:,} → {st['candidates_after']:,}    期望 {st['entropy']:.2f} bit，实得 {st['bits_gained']:.2f} bit",
                     19, C_DIM).next_to(row, RIGHT, buff=0.3)
            self.play(Transform(meter, target), Transform(bits_txt, new_bits), FadeIn(line), run_time=0.9)
            info.add(line)
            self.wait(0.6)
        done = T(f"{len(rp['steps'])} 步解出", 34, C_GREEN).to_edge(DOWN, buff=0.5)
        self.play(Write(done))
        self.wait(2)


class Replay8Scene(ReplayScene):
    replay_file = "replay8.json"


class ExpectedScoreScene(Scene):
    def construct(self):
        title = T("不只看信息量：最小化“期望步数”（3b1b 第二版）", 36).to_edge(UP)
        self.play(Write(title))
        f = T("E[步数] = p·1 + (1 − p)·(1 + f(剩余 bit))", 32, C_GREEN).shift(UP * 2.3)
        sub = T("p：这一步直接猜中的概率；f(H)：还剩 H bit 不确定性时平均还要猜几次", 22, C_DIM).next_to(f, DOWN, buff=0.2)
        self.play(Write(f), FadeIn(sub))
        curve = load("ml1_curve10.json") or load("ml1_curve8.json")
        axes = Axes(x_range=[0, 22, 2], y_range=[0, 4, 1], width=9, height=3.8).to_edge(DOWN, buff=0.7)
        axes.add(axis_labels(axes, range(0, 23, 4), range(1, 5)))
        xl = T("剩余不确定性 H（bit）", 20, C_DIM).next_to(axes, DOWN, buff=0.2)
        yl = T("还要猜几次", 20, C_DIM).next_to(axes, LEFT, buff=0.2).rotate(PI / 2)
        self.play(ShowCreation(axes), FadeIn(xl), FadeIn(yl))
        if curve and curve.get("rounds"):
            rnd = curve["rounds"][curve.get("chosen_round", 1) - 1]
            dots = VGroup(*[Dot(axes.c2p(b["x"], b["mean"]), radius=0.04, color=C_DIM) for b in rnd["bins"]])
            xs, ys = rnd["curve"]["x"], rnd["curve"]["y"]
            pts = [axes.c2p(x, y) for x, y in zip(xs, ys)]
            path = VMobject().set_points_as_corners(pts).set_stroke(C_HIT, 4)
            src = T(f"ML-1：自对弈 {rnd['games']:,} 局、{rnd['states']:,} 个局面，保序回归", 20, C_HIT).next_to(axes, UP, buff=0.1)
            self.play(LaggedStartMap(FadeIn, dots, lag_ratio=0.02), run_time=1.2)
            self.play(ShowCreation(path), FadeIn(src), run_time=1.5)
        else:
            default = [(0, 1), (1, 1.5), (2, 1.85), (3, 2.05), (4, 2.2), (6, 2.42), (8, 2.6), (10, 2.78), (14, 3.05), (21, 3.5)]
            path = VMobject().set_points_as_corners([axes.c2p(x, y) for x, y in default]).set_stroke(C_HIT, 4)
            self.play(ShowCreation(path))
        self.wait(1)
        la = T("两步前瞻：对排名前几的猜测，再模拟每个反馈之后的最佳第二手", 22).next_to(sub, DOWN, buff=0.25)
        self.play(FadeIn(la))
        self.wait(2)


class LearningScene(Scene):
    def construct(self):
        title = T("各方案在同一组题目上的平均步数", 38).to_edge(UP)
        self.play(Write(title))
        bench = load("ml_bench10.json") or load("bench10.json") or load("bench8.json")
        if not bench:
            self.add(T("缺少基准数据", 30))
            self.wait(2)
            return
        rows = [r for r in bench["results"] if r.get("avg")]
        seen, uniq = set(), []
        for r in rows:
            key = r.get("title", r.get("strategy"))
            if key in seen:
                continue
            seen.add(key)
            uniq.append(r)
        lo = min(r["avg"] for r in uniq) - 0.15
        hi = max(r["avg"] for r in uniq)
        group = VGroup()
        top_y = 2.0
        step = min(0.5, 4.6 / max(1, len(uniq)))
        for i, r in enumerate(uniq):
            y = top_y - i * step
            title_s = r.get("title", r["strategy"]) + ("（开局库）" if r.get("book_moves") else "")
            name = T(title_s, 20).move_to([-2.6, y, 0], aligned_edge=RIGHT)
            w = 6.0 * (r["avg"] - lo) / (hi - lo) if hi > lo else 1.0
            bar = Rectangle(width=max(w, 0.05), height=step * 0.7)
            bar.set_fill(C_GREEN if "ML" in title_s else C_BAR, 1).set_stroke(width=0)
            bar.move_to([-2.4, y, 0], aligned_edge=LEFT)
            val = T(f"{r['avg']:.3f}（最坏 {r['worst']}）", 18, C_DIM).next_to(bar, RIGHT, buff=0.15)
            group.add(VGroup(name, bar, val))
        for g in group:
            self.play(FadeIn(g[0]), GrowFromEdge(g[1], LEFT), FadeIn(g[2]), run_time=0.45)
        info = T(f"{bench.get('len', 10)} 格，{bench.get('sample', bench.get('games', 0)):,} 道题（固定种子）", 20, C_DIM).to_edge(DOWN, buff=0.3)
        self.play(FadeIn(info))
        self.wait(1.5)
        ml2 = load("ml2_value10.json") or load("ml2_value8.json")
        if ml2 and ml2.get("iterations"):
            self.play(*[FadeOut(m) for m in [group, info]])
            sub = T("ML-2 自对弈：每一轮用上一轮的价值网络下棋、再学习", 26).next_to(title, DOWN, buff=0.3)
            self.play(FadeIn(sub))
            ys = [it["bench"]["avg"] for it in ml2["iterations"]]
            base = ml2["baseline"]["avg"]
            lo2, hi2 = min(ys + [base]) - 0.02, max(ys + [base]) + 0.02
            axes = Axes(x_range=[0, len(ys) + 1, 1], y_range=[lo2, hi2, (hi2 - lo2) / 4], width=8, height=3.6)
            axes.add(axis_labels(axes, range(1, len(ys) + 1), [lo2 + k * (hi2 - lo2) / 4 for k in range(5)], 0, lo2, 16, "{:.3f}"))
            axes.move_to(DOWN * 0.6)
            self.play(ShowCreation(axes))
            bl = DashedLine(axes.c2p(0, base), axes.c2p(len(ys) + 1, base), color=C_DIM)
            bt = T(f"基线 E4 {base:.4f}", 18, C_DIM).next_to(bl, UP, buff=0.05).to_edge(RIGHT, buff=1)
            self.play(ShowCreation(bl), FadeIn(bt))
            pts = [axes.c2p(i + 1, y) for i, y in enumerate(ys)]
            dots = VGroup(*[Dot(p, color=C_GREEN) for p in pts])
            path = VMobject().set_points_as_corners(pts).set_stroke(C_GREEN, 3)
            self.play(ShowCreation(path), LaggedStartMap(FadeIn, dots, lag_ratio=0.2), run_time=2)
            self.wait(2)


class ComputerUseScene(Scene):
    def construct(self):
        title = T("Computer Use：看屏幕 → 想 → 动手 → 再确认", 40).to_edge(UP)
        self.play(Write(title))

        def box(text, color):
            r = RoundedRectangle(width=3.2, height=1.1, corner_radius=0.2).set_fill(color, 0.85).set_stroke(width=0)
            return VGroup(r, T(text, 22).move_to(r))

        see = VGroup(box("截图\nScreenCaptureKit", C_BAR), box("无障碍树\nAX API", C_BAR), box("文字识别\nVision OCR", C_BAR)).arrange(DOWN, buff=0.25)
        think = box("AI 模型\n（Claude / Codex）", C_PURPLE)
        act = VGroup(box("点击 / 拖拽 / 滚动\nCGEvent", C_GREEN), box("输入 / 组合键\nCGEvent", C_GREEN), box("按下元素\nAXPress（后台）", C_GREEN)).arrange(DOWN, buff=0.25)
        layout = VGroup(see, think, act).arrange(RIGHT, buff=1.2).shift(DOWN * 0.3)
        a1 = Arrow(see.get_right(), think.get_left(), buff=0.15)
        a2 = Arrow(think.get_right(), act.get_left(), buff=0.15)
        self.play(LaggedStartMap(FadeIn, see, lag_ratio=0.2))
        self.play(ShowCreation(a1), FadeIn(think))
        self.play(ShowCreation(a2), LaggedStartMap(FadeIn, act, lag_ratio=0.2))
        loop = CurvedArrow(act.get_bottom() + DOWN * 0.1, see.get_bottom() + DOWN * 0.1, angle=-PI / 3, color=C_DIM)
        lt = T("再截图确认", 20, C_DIM).next_to(loop, DOWN, buff=0.05)
        self.play(ShowCreation(loop), FadeIn(lt))
        mcp = T("通过 MCP（模型上下文协议）把这些能力作为工具提供给 AI", 24, C_HIT).to_edge(DOWN, buff=0.35)
        self.play(FadeIn(mcp))
        safety = VGroup(*[T(s, 20, C_DIM) for s in ["按 App 授权：仅本次 / 始终允许 / 拒绝", "终端、系统设置、钥匙串一律拒绝",
                                                      "⌃⌥⌘. 急停；用户一动鼠标就暂停"]]).arrange(DOWN, aligned_edge=LEFT, buff=0.1)
        safety.next_to(title, DOWN, buff=0.25)
        self.play(FadeIn(safety, shift=DOWN * 0.2))
        self.wait(3)
