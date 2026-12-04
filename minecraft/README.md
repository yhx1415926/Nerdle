# Minecraft 版 Nerdle（Fabric 26.3）

在 Minecraft 里玩本仓库的 Nerdle。规则、出题、反馈、分享码与 E4 求解器全部来自 C 核心 `libnerdle`，
通过 Java FFM（Foreign Function & Memory API）直接调用，结果与终端版、macOS 版逐位一致（每日题相同）。

## 安装

```sh
script/install_minecraft.sh     # 构建并装进 HMCL 的 26.3-Nerdle 实例（不存在时从 26.3-Fabric 复制）
```

需要 JDK 25+（脚本自动用 `/usr/libexec/java_home -v 25+` 查找）。只复制实例：`script/mc_instance.sh`。
本地库只编译了 **Apple 芯片 macOS** 版本；其他平台加载时会给出中文提示而不是崩溃。

## 两种玩法

**GUI（个人）**：按 `N`（可在“按键绑定 → Nerdle”里改）或输入 `/nerdlegui`。
直接用键盘输入等式（`x` `*` `×` 都是乘号，`/` `:` `÷` 是除号，中文输入法的全角符号也能识别），
回车提交、退格删除；也可点屏幕键盘。按钮：新随机题、每日一题、难度、8/10 格、交换律、提示（E4）、
题码打开/复制、**放置棋盘**（把当前题放到世界里的方块墙上）。
`Ctrl`/`Cmd`+`V` 把剪贴板里的等式粘贴进当前行；一局结束、最后一行翻完后按回车再来一局；再按 `N` 关闭窗口。
鼠标悬停在已翻开的格子或屏幕键盘上会显示颜色含义；不在答案里的键显示为原版禁用按钮的样式。对局保存在 `<游戏目录>/nerdle/gui.properties`。

**世界方块棋盘（多人共享）**：

| 命令 | 作用 |
|---|---|
| `/nerdle board create` | 在面前搭 10×6 的混凝土棋盘（单人世界总可用；服务器需 OP） |
| `/nerdle new [random\|daily\|easy\|normal\|hard] [长度]` | 出新题 |
| `/nerdle guess <等式>` | 提交，方块变色：黄绿=位置对，紫=有但位置不对，灰=没有 |
| `/nerdle hint` | E4 给出下一猜（可点击填入） |
| `/nerdle share`、`/nerdle open <题码或等式>` | 分享码，与终端版 / macOS 版互通 |
| `/nerdle board remove`、`/nerdle board refresh` | 拆除 / 重绘 |

棋盘位置和猜测记录存在世界的 `data/nerdle_board.dat`，读档时由 C 核心重放得出颜色与胜负。

## 结构

- `native/mc_bridge.{c,h}`：只用基本类型与字符串的薄封装，和 `core/` 的目标文件链成 `libnerdle_mc.dylib`。
- `src/main`：`NativeNerdle`（FFM 绑定）、`GameState`、`/nerdle` 命令与世界棋盘。
- `src/client`：GUI 与按键。26.x 改用 SDL3，屏幕必须调用 `TextInputManager.startTextInput` 才能收到键盘字符。
- `src/gametest`：客户端游戏测试，在真实客户端里建单人世界验证命令、方块、文字实体与 GUI，并截图。

## 测试

```sh
cd minecraft
./gradlew test                 # C 桥接层测试 + FFM 单元测试（每日题与终端版一致、交换律判胜、开局库首手）
./gradlew runClientGameTest    # 打开客户端跑完整流程，截图在 build/run/clientGameTest/screenshots/
./gradlew runClient            # 开发客户端
```
