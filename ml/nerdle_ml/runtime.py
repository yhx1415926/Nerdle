"""Shared training configuration, class-disjoint splits and reproducible reports."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path

import numpy as np


def workers(requested: int = 0) -> int:
    if requested < 0:
        raise ValueError("workers must be nonnegative")
    return requested or min(4, os.cpu_count() or 1)


def configure(seed: int, requested: str = "auto"):
    import torch
    if seed < 0:
        raise ValueError("seed must be nonnegative")
    torch.manual_seed(seed)
    torch.set_num_threads(min(4, os.cpu_count() or 1))
    available = torch.backends.mps.is_available()
    if requested == "mps" and not available:
        raise ValueError("MPS is unavailable; select --device cpu or auto")
    return torch.device("mps" if requested != "cpu" and available else "cpu")


def positive(parser: argparse.ArgumentParser, args, names: tuple[str, ...]):
    for name in names:
        if getattr(args, name) <= 0:
            parser.error(f"--{name.replace('_', '-')} must be positive")
    if not 5 <= args.len <= 10:
        parser.error("--len must be in 5..10")
    if args.seed < 0 or getattr(args, "workers", 0) < 0:
        parser.error("seed and workers must be nonnegative")


def _sample_class_members(d, classes, rng):
    from . import core
    answers = np.empty(len(classes), dtype=np.uint32)
    for i, cls in enumerate(classes):
        representative = core.lib.nb_dict_class_rep(d.ptr, int(cls))
        members = core.U32P()
        size = core.lib.nb_dict_class_members(d.ptr, representative, core.C.byref(members))
        answers[i] = members[int(rng.integers(size))]
    return answers


def _class_partition(d):
    from . import core
    count = int(core.lib.nb_dict_class_count(d.ptr))
    ordered = np.random.default_rng(2026).permutation(count)
    reserved = max(1, count // 10)
    return ordered[:reserved], ordered[reserved:]


def heldout_answers(d, count: int, seed: int = 2026):
    """A fixed 10% of classes is never exposed to any training stage."""
    test, _ = _class_partition(d)
    rng = np.random.default_rng(seed)
    test = rng.permutation(test)
    if count > 0:
        test = test[:count]
    return _sample_class_members(d, test, rng)


def answer_split(d, requested_eval: int, seed: int, training_limit: int = 0):
    """Class-disjoint training/validation, also excluding the shared test set."""
    rng = np.random.default_rng(seed)
    _, eligible = _class_partition(d)
    n_eval = min(requested_eval, max(1, len(eligible) // 3))
    n_train = len(eligible) - n_eval
    if training_limit > 0:
        n_train = min(n_train, training_limit)
    classes = rng.permutation(eligible)[:n_eval + n_train]
    answers = _sample_class_members(d, classes, rng)
    return answers[:n_eval], answers[n_eval:]


def write_report(path: Path, report: dict):
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_suffix(path.suffix + ".partial")
    temporary.write_text(json.dumps(report, ensure_ascii=False, indent=2, allow_nan=False) + "\n")
    temporary.replace(path)
