# Nerdle · 终端版

在终端里玩 10 格 Nerdle：彩色方块棋盘、屏幕键盘（可以用鼠标点击）、机器解题演示、辅助模式和基准测试。
支持 Linux、macOS、BSD、Windows，也可以在 SSH、tmux 和 Linux 控制台里运行。界面直接用 ANSI/VT 转义序列绘制，不依赖 ncurses。

终端版与 macOS 接口共用 `../core`（libnerdle）。编译时把核心源码一起编进去，不需要第三方库。

## 编译

只需要一个 C11 编译器和标准数学库；POSIX 系统另外需要系统自带的 pthread。

**Linux / macOS / BSD**

```sh
make            # 生成 ./nerdle
make check      # 自检：题库计数 + 用 E4 解 300 道 10 格题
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

主菜单：

- 每日一题、随机一题、按难度出题（简单 / 普通 / 困难）、输入分享码、经典 8 格。
- **机器解题演示**：逐步显示每一步的猜测、候选数的变化、期望信息量与实际信息量、反馈分布柱状图（按桶大小排序，对数高度，黄色标出实际出现的桶），以及当时的推荐表。
  - 空格走一步，A 自动播放，S 换策略，↑↓ 查看各步。
  - E 导出回放 JSON。
- **辅助模式**：帮你玩任何 Nerdle（5–10 格，官方 Classic 为 8 格）。
  - 先输入你在游戏里猜的等式（会预填推荐），再用 G、P、B 标颜色（也可以点击方块），程序给出剩余候选和下一步推荐。
  - U 撤销上一行。
- **基准测试**：在同一组题目上比较全部策略的平均步数、最坏步数、失败次数、步数分布和耗时。
- **设置**：提示与演示用的策略、交换律判胜、颜色、方块大小、鼠标、边框字符。设置会自动保存。
- **统计**：胜率、连胜、步数分布。

游戏中的按键：
- 数字与 `+ - * / =`：输入（`x` 也代表 ×）。
- Enter：提交。
- Backspace：删除。
- Tab：提示，按当前策略给出推荐。
- Esc：回到菜单。

结束后：
- N：再来一局。
- R：看机器怎么解这道题。
- C：用 OSC 52 把成绩复制到剪贴板。

终端宽度至少 63 列、高度至少 27 行时用大方块；更小的终端（例如 80×24）自动改用紧凑方块。
设置和统计保存在 `~/.config/nerdle/`（Windows 为 `%APPDATA%\nerdle\`）。

## 批处理命令

```sh
./nerdle --batch selftest
./nerdle --batch bench   --len 10 --strategy all --sample 10000 [--json 结果.json] [--no-book] [--commutative 0]
./nerdle --batch book    --len 10 [--strategy expected] [--root-guesses 30000] [--probes 3000]
./nerdle --batch replay  --len 10 --strategy expected --answer 12+35-7=40 --out replay.json
./nerdle --batch suggest --len 8 --history "48-32=16:pbbgpgpg" --top 5
./nerdle --batch play    --len 10 [--daily 2026-10-09 | --seed 7 | --share NB-xxxxxxxxxx]   # 行模式游戏
./nerdle --batch daily   --len 10
./nerdle --batch dict    --len 10 [--dump 全部等式.txt]
```

可用的策略有：
- `random`（E1）
- `freq`（E2）
- `entropy`（E3）
- `entropy-hard`（E3'）
- `expected`（E4）
- `lookahead`（E5）
- `minimax`（E8）

另有 `value` 和 `policy`，属于机器学习部分，需要对应的模型文件，目前暂停中。

颜色串的写法：`g` 绿、`p` 紫、`b` 黑，例如 `pbbgpgpg`。

数据文件（开局库等）默认从 `../core/data` 读取，也可以用环境变量 `NERDLE_DATA` 指定目录。
找不到时会自动退化为不依赖这些文件的算法。
