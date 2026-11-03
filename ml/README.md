# 机器学习求解与可复现实验

规则、反馈、特征、分桶与最终 MLP 推理共用 C 核心。Python 负责采集对局和 PyTorch 训练；macOS 自动使用 MPS，Linux 使用 CPU。常规运行终端与原生应用不需要 Python 或 PyTorch。

```sh
./script/py.sh python -m nerdle_ml.train --lengths 8,10 --preset balanced --include-neural
# 中断后继续；实现、参数一致且已成功的阶段会跳过
./script/py.sh python -m nerdle_ml.train --lengths 8,10 --preset balanced --include-neural --resume
./script/py.sh pytest -q
```

`quick` 用于冒烟验证，`balanced` 是本次实际训练配置，`full` 增加对局量与迭代次数。用 `--device cpu` 强制 CPU，`--workers 4` 控制采集并行度。训练状态在 `docs/data/training_status.json`，逐阶段日志在 `reports/ml/`。

| 策略 | 实现 | 产物 |
|---|---|---|
| ML-1 | E3/E4 模拟对局，按 log₂ 候选数做加权单调回归 | `core/data/curveN.learned.txt` |
| ML-2 | 含探索的自对弈、48 维状态特征、64×64 MLP 价值回归；候选动作的后续反馈组按预测值加权 | `core/data/valueN.bin` |
| ML-3 | E4 行为克隆预训练、12 维动作特征、32×32 MLP、PPO 截断目标与熵奖励 | `core/data/policyN.bin` |
| ML-4 | 3 层小型 Transformer；模仿 E4，语法掩码与束搜索逐字符生成；可选 REINFORCE | `ml/models/neuralN.pt` |

ML-4 决策时不枚举或过滤候选，仅校验生成等式是否成立。它是独立对照实验，解题能力明显弱于共享题库的策略，不作为默认玩法。ML-2/3 是混合方法，仍依赖数学候选集与 E4 动作池。

数据划分先按交换律等价类进行，固定保留 10% 的类作为所有阶段都不能接触的公共测试集。其余类按各阶段固定种子分成训练与验证集，避免排列变体泄漏。不同学习方法间允许共享训练类；各自训练、验证隔离，共同测试类始终隔离。训练日志中的“验证改善”不等同于测试改善。

```sh
./script/py.sh python -m nerdle_ml.evaluate --len 8 --sample 1000 --lookahead-sample 1000
./script/py.sh python -m nerdle_ml.evaluate --len 10 --sample 1000 --lookahead-sample 1000
./script/py.sh python script/evaluate_experiments.py --len 8
./script/py.sh python script/evaluate_experiments.py --len 10
```

前两条比较经典策略及 ML-2/3，同时报告使用开局库前两手与自主决策两种条件；后两条比较默认/学习曲线，并在公共测试集上评测纯神经模型。`--sample 0` 表示所有等式，包含训练题，只能作为全量性能检查，不能称为独立测试。

学习曲线只有在固定验证题上优于默认曲线时，才会写入运行时 `curveN.txt`。所有训练得到的最佳曲线仍保留为 `.learned.txt`，便于公平对照。ML-2/3 保存各自验证集上最好的可加载模型，同时报告是否超过 E4；保存模型并不代表超过基线。

指标包括平均猜测数、最坏步数、超过六步的失败数、完整步数分布与耗时。ML-4 另外报告六步解出率和失败按七步计的平均数，避免只统计解出题导致偏差。小网络训练使用固定种子；MPS 浮点结果在不同系统/硬件上可能有细微差异。

导出校验覆盖 PyTorch、NumPy 与 C 的数值一致性（含恒定特征的极小标准差）、有限参数、特征维数、无效文件拒绝。模型文件是本地推理格式；报告另记录长度、题库指纹与参数，开局库自身带题库指纹。
