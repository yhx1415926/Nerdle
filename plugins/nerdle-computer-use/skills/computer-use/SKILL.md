---
name: computer-use
description: 在 macOS 上看屏幕并操作 App（截图、读取无障碍树、OCR、点击、输入、按键、滚动、剪贴板），以及用本地求解器玩 Nerdle。当用户要求操作某个桌面 App、查看屏幕内容、或帮忙玩 / 解 Nerdle 时使用。
---

# 使用 nerdle-computer-use 操作 macOS

工具来自 MCP 服务器 `nerdle-computer-use`（`cu-mcp`）。它的能力与 Codex Computer Use 相同：看屏幕、读无障碍树、点击、输入、打开 App 与网址、读写剪贴板。

## 基本循环

1. **先观察**：调用 `screenshot`（整屏，或 `app=` 只截某个 App 的窗口），或调用 `ax_tree`（更精确，也更省 token）。
2. **再操作**：调用 `click`、`type_text`、`key`、`scroll`、`drag`；按钮和菜单优先用 `ax_action`（AXPress），这样不会移动用户的光标。
3. **再确认**：动作后传 `screenshot_after=true`，或再调用一次 `screenshot`，确认结果后再进行下一步。

## 坐标

- `click` 等工具默认使用**最近一次截图的像素坐标**（`space=screenshot`）。截图尺寸会在结果中写明。
- `ax_tree`、`list_windows` 给出的是**屏幕坐标（点）**。用这些坐标点击时要传 `space=screen`。
- 小字看不清时，用 `zoom` 放大局部，但点击坐标仍以原截图为准。

## 安全

- 首次操作某个 App 时，用户会看到授权弹窗。如果用户拒绝，就停止操作并说明原因。
- 终端、系统设置、钥匙串一律拒绝自动操作。需要在终端里做的事，请直接使用 shell 工具。
- 用户按下 ⌃⌥⌘. 或移动鼠标，会触发急停或接管。这时要先询问用户，得到同意后才能调用 `resume`。
- 不要输入密码或支付信息。涉及账户、隐私、安全的设置要交给用户操作。

## Nerdle

- 帮用户玩任意 Nerdle（官方 Classic 为 8 格）时：让用户提供每次的猜测和颜色（g 绿、p 紫、b 黑），然后调用 `nerdle_suggest` 获取推荐。
- 在本地出题：先调用 `nerdle_new_game`，再用 `nerdle_guess` 提交。规则是 10 格、6 次机会、先乘除后加减；交换律等价的等式也算猜中。
