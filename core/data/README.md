# 数据文件

终端版与 macOS 接口按长度 N 读取下列文件（不存在时自动退化为不依赖它们的算法）：

| 文件 | 内容 | 生成方式 |
|---|---|---|
| `bookN.bin` | 开局库（E7）：第 1 手、第 1 手每个反馈桶的第 2 手、优质探测猜测池 | `nerdle --batch book --len N` |
| `curveN.txt` | f(H) 曲线（ML-1）：log₂(候选数) → 期望还需猜测次数 | `./script/py.sh python -m nerdle_ml.fit_f --len N` |
| `valueN.bin` | 价值网络（ML-2） | `./script/py.sh python -m nerdle_ml.value_iter --len N` |
| `policyN.bin` | 策略网络（ML-3） | `./script/py.sh python -m nerdle_ml.ppo --len N` |

二进制格式见 `core/src/book.c` 与 `core/src/model.c` 文件头注释。开局库带题库指纹，规则或长度不一致时会被拒绝加载。MLP 文件检查格式、层尺寸、有限参数和标准化数据；加载到策略时还会检查输入特征维数。曲线必须有限且单调。训练与评测报告记录长度、题库指纹、参数和数据划分。

本次保存了 8/10 格价值网络、8 格策略网络及两种长度的学习曲线。未优于默认值的曲线以 `curveN.learned.txt` 保留，不自动启用。10 格 PPO 与纯神经大规模训练已按用户要求停止，参见 `docs/data/training_status.json`。
