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

## macOS 应用

SwiftUI 原生应用，macOS 14+，Apple 芯片。静态链接 C 内核，捆绑开局库和已训练模型，不需要 Python。

```sh
./script/build_app.sh && open dist/Nerdle.app
```

- **开始**：每日一题、随机题、按难度出题、自定义题、分享码，以及经典 8 格。
- **猜等式**：5–10 格，实体键盘或屏幕键盘，⌘V 粘贴整条等式；交换律等价判胜，有提示和成绩分享。
- **机器解题**：逐步或自动演示，每一步都能看到候选数变化、信息量、反馈分组图和建议表，可导出 JSON。
- **解题辅助**：在别处玩时，把猜测和颜色填进来，给出剩余候选和下一步推荐，可撤销。
- **策略比较**：在小样本上对比 E1–E8，可随时停止。
- **自主学习**：Q 学习、REINFORCE、交叉熵、UCB 四种学习器从零训练（CPU 核数可选），以人类速度回放训练局并画出学习曲线；训练在后台进行，可以同时玩游戏。
- **官网演示**：在 Chrome 里打开 nerdlegame.com，读取网页棋盘，由本地策略或学习器决定猜测并逐键点击网页键盘；屏幕顶部有停止条，也可按 ⌥⌘. 停止。
- **我的记录**：胜率、连胜、步数分布，最近 50 局可回看或交给机器分析。

详见 [macOS/README.md](macOS/README.md)。

## Minecraft 模组

Fabric 26.3 模组，经 Java FFM 直接调用同一个 C 内核，每日题和分享码与终端版、macOS 版互通。需要 JDK 25+，本地库目前只编译了 Apple 芯片 macOS 版。

```sh
./script/install_minecraft.sh    # 构建并装进 HMCL 的 26.3-Nerdle 实例
```

- **GUI（单人）**：按 `N` 或输入 `/nerdlegui`，键盘直接输入等式，支持提示、难度、8/10 格、分享码。
- **方块棋盘（多人共享）**：`/nerdle board create` 在世界里搭一面 10×6 的混凝土棋盘，`/nerdle guess <等式>` 提交后方块变色，`/nerdle hint` 给出 E4 的下一猜。棋盘和记录随存档保存。

详见 [minecraft/README.md](minecraft/README.md)。

## 其他功能

- **出题**：每日一题（按日期生成，同一天各端同一题）、按难度随机出题、自定义题和分享码（`NB-` 开头）。
- **在线自主学习**：除 macOS 应用外，也可以用 `nerdle --batch learn` 在终端里训练。

设计细节见 [docs/设计与验证.md](docs/设计与验证.md)。
