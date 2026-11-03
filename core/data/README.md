# 数据文件

终端版与 macOS 接口按长度 N 读取下列文件（不存在时自动退化为不依赖它们的算法）：

| 文件 | 内容 | 生成方式 |
|---|---|---|
| `bookN.bin` | 开局库（E7）：第 1 手、第 1 手每个反馈桶的第 2 手、优质探测猜测池 | `nerdle --batch book --len N` |
| `curveN.txt` | f(H) 曲线（ML-1）：log₂(候选数) → 期望还需猜测次数 | `uv run python -m nerdle_ml.fit_f --len N` |
| `valueN.bin` | 价值网络（ML-2） | `uv run python -m nerdle_ml.value_iter --len N` |
| `policyN.bin` | 策略网络（ML-3） | `uv run python -m nerdle_ml.ppo --len N` |

二进制格式见 `core/src/book.c` 与 `core/src/model.c` 文件头注释。文件带题库指纹，规则或长度不一致时会被拒绝加载。
