# Nerdle · 终端版

在终端里出题、分享并玩 Nerdle：每日题、随机题、难度分档、自定义等式，配有彩色棋盘和可点击的屏幕键盘。默认 10 格，也支持经典 8 格及分享码里的 5–10 格题。
支持 Linux、macOS、BSD、Windows，也可以在 SSH、tmux 和 Linux 控制台里运行。界面直接用 ANSI/VT 转义序列绘制，不依赖 ncurses。

终端版与 macOS 接口共用 `../core`（libnerdle）。编译时把核心源码一起编进去，不需要第三方库。

## 编译

只需要一个 C11 编译器和标准数学库；POSIX 系统另外需要系统自带的 pthread。

**Linux / macOS / BSD**

```sh
make            # 生成 ./nerdle
make check      # 自检：题库计数 + 用 E4 解 300 道 10 格题
make ui-check   # 无窗口验证各页面布局、文字对齐、鼠标热区与色彩降级
make input-check # 轻量检查分片按键、UTF-8、粘贴与输入缓冲，无需求解题库
```

各平台安装编译器：Debian/Ubuntu 用 `sudo apt install build-essential`；macOS 用 `xcode-select --install`；FreeBSD 用 `gmake`。

**Windows**（推荐在 Windows Terminal 中运行）

- 在 “x64 Native Tools Command Prompt for VS” 中执行 `build.bat`（MSVC）；装了 MinGW-w64 的话，`build.bat` 会改用 gcc。
- 或者用 CMake：
  ```bat
  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
  cmake --build build --config Release
  ```

项目目录在 Mac 与虚拟机之间共享时，`make` 会按“系统-架构”记录上次编译的平台。换了平台会自动重新编译，不会误用另一平台的可执行文件。

## 交互界面

```sh
./nerdle                      # 自动检测颜色
./nerdle --color 256          # truecolor | 256 | 16 | none（黑白，用 [ ] ( ) 标记颜色）
./nerdle --ascii --no-mouse
```

宽窗口的主菜单采用双列卡片，方向键移动、Tab 顺序选择、数字键直接进入。窄窗口自动切换为单列。

主菜单：

- **每日一题**：本地生成，同一天、相同长度得到同一道题。
- **随机一题 / 按难度出题**：10 格，按交换律等价类均匀抽题。难度依据运算结构与重复字符估计；完成后按 N 会保留所选难度。
- **自定义出题**：输入 5–10 字符的等式（如 `12+35-7=40`），程序检查本地规则和等式是否成立，再生成 `NB-` 分享码。题目卡片中按 C 复制题码，Enter 开始这道题，N 重新编辑。
- **输入分享码**：校验题码后直接开始，自动识别长度。出题者可以把题码交给朋友，在本地打开同一道题。
- **经典 8 格**：随机一道较短的题目。
- **继续上局**：游戏中 Esc 回菜单，按 R 回到当前对局，保留已提交的行和正在输入的内容。
以下功能收在 **更多工具** 中：

- **机器解题演示**：逐步显示每一步的猜测、候选数的变化、期望信息量与实际信息量、反馈分布柱状图（按桶大小排序，对数高度，黄色标出实际出现的桶），以及当时的推荐表。
  - 空格走一步，A 自动播放，S 换策略，↑↓ 查看各步。
  - E 导出回放 JSON。
  - 小窗口按 Tab 在棋盘与分析表之间切换；表格按实际终端列宽对齐中文和等式。
- **辅助模式**：帮你玩任何 Nerdle（5–10 格，官方 Classic 为 8 格）。
  - 先输入你在游戏里猜的等式（会预填推荐），再用 G、P、B 标颜色（也可以点击方块），程序给出剩余候选和下一步推荐。
  - U 撤销并重新编辑上一行反馈，N 开始新题，V 在窄窗口切换棋盘与建议。
  - 输入会先校验等式；矛盾的反馈不会消耗记录，草稿与颜色会保留。全绿后进入完成状态。交换律设置在开始辅助记录时固定。
  - 可直接点击格子切换颜色；完整历史会显示最近的行。
- **基准测试**：手动比较同一批小样本题目，默认 50 题、最多 200 题。最多两个计算线程，Esc 可在当前一步后停止；已完成策略的结果保留。
- **设置**：提示与演示用的策略、交换律判胜、颜色、方块大小、鼠标、边框字符。设置会自动保存。
- **统计**：胜率、连胜、步数分布。
- **规则与帮助**：自动换行，↑↓、PageUp / PageDown 滚动，Home / End 跳转首尾。
- 基准表在窄窗口支持 ↑↓ 滚动，保留策略名称与关键结果。

游戏中的按键：
- 数字与 `+ - * / =`：输入（`x` 也代表 ×）。
- Enter：提交。
- Backspace：删除。
- Ctrl+U：清空当前输入；自定义、分享码和辅助模式的等式输入也支持。
- Tab：提示，按当前策略给出推荐。
- P：复制当前题目的分享码（不会显示答案）。
- Esc：回到菜单。

支持直接输入或粘贴 `× ÷ −`。POSIX 终端支持 bracketed paste 时，粘贴只填写草稿，末尾换行不会自动提交；检查后按 Enter 确认。SSH 中分片到达的方向键与运算符会保留到接收完整，长输入不会因每帧按键数限制被截断。

结束后：
- N：再来一局。
- R：看机器怎么解这道题。
- C：用 OSC 52 把成绩复制到剪贴板。

界面至少需要 44×24，推荐 80×24 或更大。内容区域统一居中；大窗口使用带上下留白的卡片、完整高度的数字键，以及右侧规则栏，80×24 自动使用紧凑布局。即使设置了大方块，窗口放不下时也会自动收紧。

使用低饱和的绿、灰紫与中性色，256 色模式按真实终端调色板选取最近颜色；16 色模式使用基本绿、紫保留反馈区分。棋盘和按键采用统一的实心矩形，当前输入位置以浅色下划线标记；错误与提示紧邻棋盘。缺失字符显示为深灰；黑白模式用 `[ ]`、`( )` 与文字样式区分。

复制使用终端的 OSC 52 协议，需要终端支持；题目卡片也会显示完整分享码，方便手动复制。
设置和统计保存在 `~/.config/nerdle/`（Windows 为 `%APPDATA%\nerdle\`）。

## 批处理命令

```sh
./nerdle --batch selftest
./nerdle --batch bench   --len 10 --strategy all --sample 10000 [--json 结果.json] [--no-book] [--commutative 0]
./nerdle --batch book    --len 10 [--strategy expected] [--root-guesses 30000] [--probes 3000]
./nerdle --batch book    --exhaustive --len 10 [--joint K] [--state 目录] [--threads N]   # 全量，可续跑
./nerdle --batch book    --estimate   --len 10 [--joint K]                                # 抽样测速
./nerdle --batch replay  --len 10 --strategy expected --answer 12+35-7=40 --out replay.json
./nerdle --batch suggest --len 8 --history "48-32=16:pbbgpgpg" --top 5
./nerdle --batch play    --len 10 [--daily 2026-10-09 | --seed 7 | --share NB-xxxxxxxxxx]   # 行模式游戏
./nerdle --batch daily   --len 10
./nerdle --batch dict    --len 10 [--dump 全部等式.txt]
./nerdle --batch learn   --algo all --len 8 --threads 2 --episodes 2000 [--reward win=10,step=-1,loss=-10,info=0] [--save f] [--load f] [--watch]
```

`book --exhaustive` 不抽样：第 1 步对全部猜测、全部答案精确计算 E4，前 3000 名作探测池；第 2 步在第 1 手的每个反馈桶里遍历全部猜测（候选不超过 12 个的桶先取全量 E4 前 512 名作探测，再做残局精确解）。`--joint K` 对第 1 步前 K 名各做一遍完整第 2 步，按两步联合期望 J = 1 + Σ p_b·V₂(b) 选第 1 手。每完成一块就写入状态目录（默认 `exhaustive10/`），Ctrl-C 或断线后用同一命令续跑；参数（题库、曲线、交换律、残局阈值）不同时拒绝混用。产物为开局库和同名 `.report.json`（第 1 步前 100 名、联合排名、与旧库的差异）。10 格每趟约 2×10¹² 次反馈计算，耗时见 `../docs/全量开局库计算.md`；服务器上用 `../script/run_exhaustive.sh K`。

`learn` 让 Q 学习、策略梯度、交叉熵进化、UCB 专家选择从零开始在线训练（5–8 格），每秒打印速度、胜率和平均步数，结束时显示各自最近的一局训练。`--watch` 训练继续进行，并按人类速度回放最新训练局，回车看下一局。

可用的策略有：
- `random`（E1）
- `freq`（E2）
- `entropy`（E3）
- `entropy-hard`（E3'）
- `expected`（E4）
- `lookahead`（E5）
- `minimax`（E8）

另有 `value` 和 `policy`，分别使用价值网络和策略网络。已提供 8/10 格价值网络与 8 格策略网络；其他长度没有模型时会明确提示。训练与评测口径见 `../ml/README.md`。

颜色串的写法：`g` 绿、`p` 紫、`b` 黑，例如 `pbbgpgpg`。

数据文件（开局库等）默认从 `../core/data` 读取，也可以用环境变量 `NERDLE_DATA` 指定目录。
找不到时会自动退化为不依赖这些文件的算法。
