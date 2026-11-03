"""把 PyTorch 的全连接网络导出为 C 端 nb_mlp 读取的二进制格式（见 core/src/model.c）。"""

from __future__ import annotations

import struct
from pathlib import Path

import numpy as np
import torch
from torch import nn


class MLP(nn.Module):
    """隐藏层 ReLU、输出层线性的多层感知机；输入先按 mean/std 标准化，输出再按 scale/bias 还原。"""

    def __init__(self, n_in: int, hidden: tuple[int, ...] = (64, 64)):
        super().__init__()
        dims = [n_in, *hidden, 1]
        layers: list[nn.Module] = []
        for i in range(len(dims) - 1):
            layers.append(nn.Linear(dims[i], dims[i + 1]))
            if i + 2 < len(dims):
                layers.append(nn.ReLU())
        self.net = nn.Sequential(*layers)
        self.register_buffer("mean", torch.zeros(n_in))
        self.register_buffer("std", torch.ones(n_in))
        self.register_buffer("out_scale", torch.tensor(1.0))
        self.register_buffer("out_bias", torch.tensor(0.0))

    def set_normalization(self, x: np.ndarray, y: np.ndarray | None = None):
        x = np.asarray(x, dtype=np.float32)
        if x.ndim != 2 or x.shape[1] != self.mean.numel() or not len(x) or not np.isfinite(x).all():
            raise ValueError("normalization needs a nonempty finite feature matrix")
        if y is not None and (len(y) != len(x) or not np.isfinite(y).all()):
            raise ValueError("normalization targets must be finite and match features")
        device = self.mean.device
        self.mean.copy_(torch.as_tensor(x.mean(0), dtype=torch.float32, device=device))
        self.std.copy_(torch.as_tensor(np.maximum(x.std(0), 1e-6), dtype=torch.float32, device=device))
        if y is not None:
            self.out_bias.copy_(torch.tensor(float(y.mean()), device=device))
            self.out_scale.copy_(torch.tensor(float(max(y.std(), 1e-3)), device=device))

    def raw(self, x: torch.Tensor) -> torch.Tensor:
        """标准化输入 → 网络原始输出（训练时对标准化后的目标做回归）。"""
        return self.net((x - self.mean) / self.std).squeeze(-1)

    def forward(self, x: torch.Tensor) -> torch.Tensor:
        return self.raw(x) * self.out_scale + self.out_bias


def save_mlp(model: MLP, path: Path) -> None:
    linears = [m for m in model.net if isinstance(m, nn.Linear)]
    dims = [linears[0].in_features] + [m.out_features for m in linears]
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    if len(linears) > 8 or max(dims) > 512 or dims[-1] != 1:
        raise ValueError("model dimensions exceed the C runtime format")
    if any(not torch.isfinite(t).all() for t in model.state_dict().values()):
        raise ValueError("cannot export non-finite parameters")
    temporary = path.with_suffix(path.suffix + ".partial")
    with open(temporary, "wb") as f:
        f.write(b"NBMLP1\0\0")
        f.write(struct.pack("<I", len(linears)))
        f.write(struct.pack(f"<{len(dims)}I", *dims))
        f.write(model.mean.detach().cpu().numpy().astype("<f4").tobytes())
        f.write(model.std.detach().cpu().numpy().astype("<f4").tobytes())
        for m in linears:
            f.write(m.weight.detach().cpu().numpy().astype("<f4").tobytes())  # [out][in]
            f.write(m.bias.detach().cpu().numpy().astype("<f4").tobytes())
        f.write(struct.pack("<ff", float(model.out_scale), float(model.out_bias)))
    temporary.replace(path)


def numpy_forward(params: dict, x: np.ndarray) -> np.ndarray:
    """与 C 端一致的前向计算（自对弈子进程里用，不需要 torch）。"""
    h = (x - params["mean"]) / params["std"]
    ws, bs = params["w"], params["b"]
    for i, (w, b) in enumerate(zip(ws, bs)):
        h = h @ w.T + b
        if i + 1 < len(ws):
            h = np.maximum(h, 0)
    return h[..., 0] * params["out_scale"] + params["out_bias"]


def to_numpy_params(model: MLP) -> dict:
    linears = [m for m in model.net if isinstance(m, nn.Linear)]
    return {
        "mean": model.mean.detach().cpu().numpy(),
        "std": model.std.detach().cpu().numpy(),
        "w": [m.weight.detach().cpu().numpy() for m in linears],
        "b": [m.bias.detach().cpu().numpy() for m in linears],
        "out_scale": float(model.out_scale),
        "out_bias": float(model.out_bias),
    }
