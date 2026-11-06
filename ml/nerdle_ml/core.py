"""libnerdle 的 ctypes 绑定。

C 核心（core/）编译成共享库后由这里调用：反馈、过滤、分桶、熵、特征提取和基准都在 C 里多线程完成，
Python 只负责组织训练数据与 PyTorch 训练。结构体布局与 core/include/nerdle.h 一一对应。
"""

from __future__ import annotations

import ctypes as C
import os
import platform
import subprocess
from dataclasses import dataclass
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
CORE = ROOT / "core"
DATA = CORE / "data"

NB_FEATURES = 48
NB_ACTION_FEATURES = 12
NB_MAX_LEN = 10
NB_MAX_ROWS = 10

STRATEGIES = ["random", "freq", "entropy", "entropy-hard", "expected", "lookahead", "minimax", "value", "policy"]
STRAT = {name: i for i, name in enumerate(STRATEGIES)}
SYMBOLS = "0123456789+-*/="


def _lib_path() -> Path:
    ext = "dylib" if platform.system() == "Darwin" else "dll" if os.name == "nt" else "so"
    return CORE / "build" / f"{platform.system()}-{platform.machine()}" / f"libnerdle.{ext}"


def _load() -> C.CDLL:
    """加载共享库；先让 make 做一次增量构建，避免改了 C 源码后仍加载旧库。"""
    path = _lib_path()
    try:
        subprocess.run(["make", "-C", str(CORE), "-s"], check=True)
    except (OSError, subprocess.CalledProcessError):
        if not path.exists():  # 没有 make（如 Windows）且库也不存在：无法继续
            raise
    return C.CDLL(str(path))


lib = _load()


class GuessStats(C.Structure):
    _fields_ = [
        ("entropy", C.c_double),
        ("p_win", C.c_double),
        ("expected_rest", C.c_double),
        ("expected_guesses", C.c_double),
        ("max_bucket", C.c_uint32),
        ("buckets", C.c_uint32),
    ]


class Suggestion(C.Structure):
    _fields_ = [("guess", C.c_uint32), ("score", C.c_double), ("stats", GuessStats), ("is_candidate", C.c_int)]


class Curve(C.Structure):
    _fields_ = [("points", C.c_int), ("x", C.c_float * 64), ("y", C.c_float * 64)]


class SolverOpts(C.Structure):
    _fields_ = [
        ("threads", C.c_int),
        ("commutative", C.c_int),
        ("max_rows", C.c_int),
        ("seed", C.c_uint64),
        ("pool_size", C.c_uint32),
        ("sample_size", C.c_uint32),
        ("refine_top", C.c_uint32),
        ("lookahead_k", C.c_uint32),
        ("endgame", C.c_uint32),
        ("top_k", C.c_uint32),
        ("book", C.c_void_p),
        ("book_moves", C.c_int),
        ("value", C.c_void_p),
        ("policy", C.c_void_p),
        ("curve", C.POINTER(Curve)),
    ]


class BenchResult(C.Structure):
    _fields_ = [
        ("games", C.c_uint32),
        ("avg", C.c_double),
        ("worst", C.c_int),
        ("fails", C.c_uint32),
        ("hist", C.c_uint32 * (NB_MAX_ROWS + 2)),
        ("ms_per_game", C.c_double),
        ("ms_per_move", C.c_double),
    ]


def _sig(name, res, *args):
    f = getattr(lib, name)
    f.restype = res
    f.argtypes = list(args)
    return f


P = C.c_void_p
U32 = C.c_uint32
U8P = C.POINTER(C.c_uint8)
U32P = C.POINTER(C.c_uint32)
FP = C.POINTER(C.c_float)

_sig("nb_dict_build", P, C.c_int, C.c_uint, C.c_int)
_sig("nb_dict_free", None, P)
_sig("nb_dict_size", U32, P)
_sig("nb_dict_len", C.c_int, P)
_sig("nb_dict_hash", C.c_uint64, P)
_sig("nb_dict_syms", U8P, P, U32)
_sig("nb_dict_find", C.c_int64, P, U8P)
_sig("nb_dict_class", U32, P, U32)
_sig("nb_dict_class_count", U32, P)
_sig("nb_dict_class_rep", U32, P, U32)
_sig("nb_dict_class_members", U32, P, U32, C.POINTER(U32P))
_sig("nb_feedback", C.c_uint16, U8P, U8P, C.c_int)
_sig("nb_fb_win", C.c_uint16, C.c_int)
_sig("nb_check", C.c_int, U8P, C.c_int, C.c_uint, C.POINTER(C.c_int64), C.POINTER(C.c_int64))
_sig("nb_pick_random", U32, P, C.POINTER(C.c_uint64), C.c_int)
_sig("nb_solver_opts_default", None, C.POINTER(SolverOpts), C.c_int)
_sig("nb_solver_new", P, P, C.c_int, C.POINTER(SolverOpts))
_sig("nb_solver_free", None, P)
_sig("nb_solver_reset", None, P)
_sig("nb_solver_seed", None, P, C.c_uint64)
_sig("nb_solver_apply", U32, P, U32, C.c_uint16)
_sig("nb_solver_candidates", U32, P, C.POINTER(U32P))
_sig("nb_solver_rows", C.c_int, P)
_sig("nb_solver_suggest", C.c_int, P, C.POINTER(Suggestion), C.c_int)
_sig("nb_solver_choose", U32, P)
_sig("nb_solver_eval", GuessStats, P, U32)
_sig("nb_action_features", C.c_int, P, U32, FP)
_sig("nb_features", C.c_int, P, U32P, U32, C.c_int, FP)
_sig("nb_guess_eval", GuessStats, P, U32, U32P, U32, C.c_int)
_sig("nb_partition", U32, P, U32, U32P, U32, C.c_int, U32P)
_sig("nb_mlp_load", P, C.c_char_p)
_sig("nb_mlp_free", None, P)
_sig("nb_mlp_inputs", C.c_int, P)
_sig("nb_mlp_eval", C.c_float, P, FP)
_sig("nb_curve_default", None, C.POINTER(Curve))
_sig("nb_curve_load", C.c_int, C.POINTER(Curve), C.c_char_p)
_sig("nb_book_load", P, C.c_char_p, P)
_sig("nb_book_free", None, P)
_sig("nb_book_first", U32, P)
_sig("nb_bench", C.c_int, P, C.c_int, C.POINTER(SolverOpts), U32P, U32, C.POINTER(BenchResult), U32P, P, P)
_sig("nb_default_threads", C.c_int)

NONE = 0xFFFFFFFF


def syms_to_str(syms) -> str:
    return "".join(SYMBOLS[s] for s in syms)


def str_to_syms(s: str) -> list[int]:
    return [SYMBOLS.index(ch) for ch in s.replace("×", "*").replace("÷", "/").replace("−", "-")]


class Dict:
    """题库（全部合法等式，按字典序排序）。"""

    _cache: dict[int, "Dict"] = {}

    def __init__(self, length: int):
        if not 5 <= length <= NB_MAX_LEN:
            raise ValueError("length must be in 5..10")
        self.len = length
        self.ptr = lib.nb_dict_build(length, 0, 0)
        if not self.ptr:
            raise RuntimeError("could not build dictionary")
        self.size = lib.nb_dict_size(self.ptr)
        self.hash = lib.nb_dict_hash(self.ptr)
        self.win = lib.nb_fb_win(length)

    @classmethod
    def get(cls, length: int) -> "Dict":
        if length not in cls._cache:
            cls._cache[length] = Dict(length)
        return cls._cache[length]

    def syms(self, i: int) -> list[int]:
        if not 0 <= i < self.size:
            raise IndexError(i)
        p = lib.nb_dict_syms(self.ptr, i)
        return [p[k] for k in range(self.len)]

    def eq(self, i: int) -> str:
        return syms_to_str(self.syms(i))

    def find(self, s: str) -> int:
        try:
            syms = str_to_syms(s)
        except ValueError:
            return -1
        if len(syms) != self.len:
            return -1
        arr = (C.c_uint8 * self.len)(*syms)
        return int(lib.nb_dict_find(self.ptr, arr))

    def cls(self, i: int) -> int:
        return int(lib.nb_dict_class(self.ptr, i))

    def feedback(self, g: int, a: int) -> int:
        return int(lib.nb_feedback(lib.nb_dict_syms(self.ptr, g), lib.nb_dict_syms(self.ptr, a), self.len))

    def sample(self, n: int, seed: int) -> np.ndarray:
        rng = np.random.default_rng(seed)
        if n <= 0 or n >= self.size:
            return np.arange(self.size, dtype=np.uint32)
        return rng.choice(self.size, size=n, replace=False).astype(np.uint32)


class Model:
    """C 端加载的 MLP（价值或策略网络）。"""

    def __init__(self, path: Path):
        self.ptr = lib.nb_mlp_load(str(path).encode())
        if not self.ptr:
            if Path(path).exists():
                raise ValueError(f"invalid model: {path}")
            raise FileNotFoundError(path)

    @property
    def inputs(self):
        if not self.ptr:
            raise RuntimeError("model is closed")
        return int(lib.nb_mlp_inputs(self.ptr))

    def evaluate(self, values) -> float:
        values = np.ascontiguousarray(values, dtype=np.float32)
        if values.shape != (self.inputs,) or not np.isfinite(values).all():
            raise ValueError("incorrect or non-finite model input")
        return float(lib.nb_mlp_eval(self.ptr, values.ctypes.data_as(FP)))

    def close(self):
        if getattr(self, "ptr", None):
            lib.nb_mlp_free(self.ptr)
            self.ptr = None

    def __del__(self):
        self.close()


class Book:
    def __init__(self, path: Path, d: Dict):
        self.ptr = lib.nb_book_load(str(path).encode(), d.ptr)
        if not self.ptr:
            raise FileNotFoundError(path)

    def __del__(self):
        if getattr(self, "ptr", None):
            lib.nb_book_free(self.ptr)
            self.ptr = None


def load_curve(path: Path | None) -> Curve | None:
    if path is None or not Path(path).exists():
        return None
    c = Curve()
    if lib.nb_curve_load(C.byref(c), str(path).encode()) != 0:
        return None
    return c


@dataclass
class Config:
    """求解器配置（保存对 C 对象的引用，防止被回收）。"""

    length: int
    strategy: str = "expected"
    commutative: bool = True
    threads: int = 0
    seed: int = 0x5EED2026
    use_book: bool = False
    book_moves: bool = True
    value: Model | None = None
    policy: Model | None = None
    curve: Curve | None = None
    top_k: int | None = None
    book: Book | None = None

    def opts(self) -> SolverOpts:
        if not 5 <= self.length <= NB_MAX_LEN or self.strategy not in STRAT:
            raise ValueError("invalid solver length or strategy")
        if self.value is not None and self.value.inputs != NB_FEATURES:
            raise ValueError("value model must have 48 inputs")
        if self.policy is not None and self.policy.inputs != NB_ACTION_FEATURES:
            raise ValueError("policy model must have 12 inputs")
        o = SolverOpts()
        lib.nb_solver_opts_default(C.byref(o), self.length)
        o.threads = self.threads
        o.commutative = int(self.commutative)
        o.seed = self.seed
        if self.top_k:
            o.top_k = self.top_k
        if self.use_book:
            if self.book is None:
                p = DATA / f"book{self.length}.bin"
                if p.exists():
                    self.book = Book(p, Dict.get(self.length))
            if self.book is not None:
                o.book = self.book.ptr
                o.book_moves = int(self.book_moves)
        if self.value is not None:
            o.value = self.value.ptr
        if self.policy is not None:
            o.policy = self.policy.ptr
        if self.curve is not None:
            o.curve = C.pointer(self.curve)
        self._opts = o  # 持有引用
        return o


class Solver:
    def __init__(self, d: Dict, cfg: Config):
        if d.len != cfg.length:
            raise ValueError("solver configuration does not match dictionary length")
        self.d = d
        self.cfg = cfg
        self.opts = cfg.opts()
        self.ptr = lib.nb_solver_new(d.ptr, STRAT[cfg.strategy], C.byref(self.opts))
        if not self.ptr:
            raise ValueError("invalid solver configuration")

    def __del__(self):
        if getattr(self, "ptr", None):
            lib.nb_solver_free(self.ptr)
            self.ptr = None

    def reset(self, seed: int | None = None):
        lib.nb_solver_reset(self.ptr)
        if seed is not None:
            lib.nb_solver_seed(self.ptr, seed)

    def apply(self, guess: int, fb: int) -> int:
        return int(lib.nb_solver_apply(self.ptr, guess, fb))

    def candidates(self) -> np.ndarray:
        p = U32P()
        n = lib.nb_solver_candidates(self.ptr, C.byref(p))
        return np.ctypeslib.as_array(p, shape=(n,)).copy() if n else np.zeros(0, dtype=np.uint32)

    def n(self) -> int:
        p = U32P()
        return int(lib.nb_solver_candidates(self.ptr, C.byref(p)))

    def rows(self) -> int:
        return int(lib.nb_solver_rows(self.ptr))

    def choose(self) -> int:
        return int(lib.nb_solver_choose(self.ptr))

    def suggest(self, k: int) -> list[Suggestion]:
        if k <= 0:
            return []
        k = min(k, self.d.size)
        arr = (Suggestion * k)()
        m = lib.nb_solver_suggest(self.ptr, arr, k)
        return [arr[i] for i in range(m)]

    def stats(self, guess: int) -> GuessStats:
        if not 0 <= guess < self.d.size:
            raise IndexError(guess)
        return lib.nb_solver_eval(self.ptr, guess)

    def features(self) -> np.ndarray:
        """当前候选集的局面特征 φ(S)。"""
        out = np.zeros(NB_FEATURES, dtype=np.float32)
        p = U32P()
        n = lib.nb_solver_candidates(self.ptr, C.byref(p))
        lib.nb_features(self.d.ptr, p, n, self.rows(), out.ctypes.data_as(FP))
        return out

    def action_features(self, guess: int) -> np.ndarray:
        out = np.zeros(NB_ACTION_FEATURES, dtype=np.float32)
        lib.nb_action_features(self.ptr, guess, out.ctypes.data_as(FP))
        return out


def bucket_sizes(d: Dict, guess: int, cands: np.ndarray | None = None, commutative: bool = True) -> np.ndarray:
    """猜测 guess 把候选集分成的各个反馈桶的大小（降序）。cands 省略时为整个题库。"""
    if cands is None:
        cands = np.arange(d.size, dtype=np.uint32)
    cands = np.ascontiguousarray(cands, dtype=np.uint32)
    hist = np.zeros(3 ** d.len, dtype=np.uint32)
    lib.nb_partition(d.ptr, guess, cands.ctypes.data_as(U32P), len(cands), int(commutative), hist.ctypes.data_as(U32P))
    sizes = hist[hist > 0]
    return np.sort(sizes)[::-1]


def guess_stats(d: Dict, guess: int, cands: np.ndarray | None = None, commutative: bool = True) -> GuessStats:
    if cands is None:
        cands = np.arange(d.size, dtype=np.uint32)
    cands = np.ascontiguousarray(cands, dtype=np.uint32)
    return lib.nb_guess_eval(d.ptr, guess, cands.ctypes.data_as(U32P), len(cands), int(commutative))


def set_features(d: Dict, ids: np.ndarray, rows: int) -> np.ndarray:
    out = np.zeros(NB_FEATURES, dtype=np.float32)
    ids = np.ascontiguousarray(ids, dtype=np.uint32)
    lib.nb_features(d.ptr, ids.ctypes.data_as(U32P), len(ids), rows, out.ctypes.data_as(FP))
    return out


def bench(d: Dict, cfg: Config, answers: np.ndarray) -> dict:
    """C 端多线程基准：返回平均步数、最坏、失败数、分布与耗时。"""
    o = cfg.opts()
    answers = np.ascontiguousarray(answers, dtype=np.uint32)
    if not len(answers) or np.any(answers >= d.size):
        raise ValueError("benchmark needs valid answers")
    steps = np.zeros(len(answers), dtype=np.uint32)
    r = BenchResult()
    lib.nb_bench(d.ptr, STRAT[cfg.strategy], C.byref(o), answers.ctypes.data_as(U32P), len(answers), C.byref(r),
                 steps.ctypes.data_as(U32P), None, None)
    return {
        "strategy": cfg.strategy,
        "games": int(r.games),
        "avg": float(r.avg),
        "worst": int(r.worst),
        "fails": int(r.fails),
        "hist": [int(x) for x in r.hist],
        "ms_per_game": float(r.ms_per_game),
        "steps": steps,
    }
