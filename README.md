# Nerdle 10 格

猜出一个 10 个字符的四则运算等式。一个 C 内核，四个前端：终端、macOS、Minecraft、机器学习。

| 目录 | 内容 |
|---|---|
| `core/` | C11 内核 libnerdle：规则、题库、反馈、出题、求解策略、开局库、在线学习。接口见 `core/include/nerdle.h` |
| `terminal/` | 终端版，Linux / macOS / BSD / Windows，不依赖 ncurses。见 [terminal/README.md](terminal/README.md) |
| `macOS/` | SwiftUI 原生应用（macOS 14+），通过 SwiftPM 模块 `CNerdle` 调用内核。见 [macOS/README.md](macOS/README.md) |
| `minecraft/` | Fabric 模组，经 Java FFM 调用内核。见 [minecraft/README.md](minecraft/README.md) |
| `ml/` | 机器学习实验与已训练模型。见 [ml/README.md](ml/README.md) |
| `docs/` | 设计说明；`docs/data/` 是基准与训练结果 |

## 快速开始

```sh
cd terminal && make && ./nerdle          # 终端版（Windows 用 build.bat 或 CMake）
./script/build_app.sh && open dist/Nerdle.app   # macOS 应用
./script/install_minecraft.sh            # Minecraft 模组
./script/check_local.sh                  # 轻量自检
```

## 规则

- 6 次机会，每次猜测本身也必须是成立的等式。
- 字符为 `0–9 + − × ÷ =`，只有一个 `=`；先乘除后加减，中间结果可以是分数或负数。
- 右边是非负整数；数字不能有前导零。
- 反馈：**绿**表示位置对，**紫**表示有这个字符但位置不对，**黑**表示没有这个字符。
- 交换律等价（可关闭）：猜 `35-7+12=40` 也算猜中 `12+35-7=40`。

10 格共有 **1,404,041** 个合法等式（589,898 个交换律等价类），8 格有 17,723 个。

## 求解策略

每次猜测都会把剩余候选按反馈分成若干桶，策略的区别在于怎么选这次切分。

| 编号 | 策略 | 做法 |
|---|---|---|
| E1 | 随机 | 从候选里随机挑一个 |
| E2 | 位置频率 | 按每个位置的字符频率打分 |
| E3 | 最大熵 | 选反馈分布熵最大的猜测 |
| E4 | 期望步数 | 最小化预计剩余步数（默认策略） |
| E5 | 两步前瞻 | 对 E4 的前 K 名再算一步 |
| E6 | 残局精确解 | 候选 ≤ 12 时做记忆化搜索 |
| E7 | 开局库 | 预先算好前两手（`core/data/bookN.bin`） |
| E8 | 最大桶最小 | 只看最坏情况 |

10 格开局：`76+3-21=58`（12.79 bit，平均剩 380 个候选）。

## 结果

| | 平均步数 | 最坏 |
|---|---|---|
| 8 格全部题，E4 | 2.964 | 6 |
| 10 格全部 1,404,041 题，E4 | **3.249** | 6 |
| 10 格抽 10,000 题，E1 随机 | 3.732 | 9 |
| 10 格抽 10,000 题，E3 最大熵 | 3.366 | 5 |

各策略的完整数据在 `docs/data/bench8.json`、`bench10.json`，开局库的计算过程见 [docs/全量开局库计算.md](docs/全量开局库计算.md)。机器学习方案没有超过 E4。

```sh
./terminal/nerdle --batch bench --len 10 --sample 10000 --strategy all
./terminal/nerdle --batch book --len 10   # 重新生成开局库
```

## 其他功能

- **出题**：每日一题（按日期生成，同一天各端同一题）、按难度随机出题、自定义题和分享码（`NB-` 开头）。
- **在线自主学习**：四种从零学起的学习器（Q 学习、REINFORCE、交叉熵、UCB），在 macOS 应用的“自主学习”页或 `nerdle --batch learn` 里运行。
- **官网演示**：macOS 应用在 Chrome 里打开 nerdlegame.com，读取棋盘、点击网页键盘，自动解题。

设计细节见 [docs/设计与验证.md](docs/设计与验证.md)。
