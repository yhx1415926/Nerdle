#!/usr/bin/env bash
# 构建并安装 Computer Use 工具到固定位置，便于在 MCP 客户端注册，也便于系统记住授权。
#   ./script/install_mcp.sh                 构建 release 并安装到 ~/Library/Application Support/NerdleCU
#   ./script/install_mcp.sh --register-claude   另外执行 claude mcp add（需要已安装 Claude Code）
#   ./script/install_mcp.sh --register-codex    另外把配置追加到 ~/.codex/config.toml
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/build_env.sh"
cd "$PROJECT_ROOT"

DEST="$HOME/Library/Application Support/NerdleCU"
xcrun swift build "${SWIFT_BUILD_ARGS[@]}" -c release --product cu
xcrun swift build "${SWIFT_BUILD_ARGS[@]}" -c release --product cu-mcp
xcrun swift build "${SWIFT_BUILD_ARGS[@]}" -c release --product cu-testbench
BIN="$(xcrun swift build "${SWIFT_BUILD_ARGS[@]}" -c release --show-bin-path)"

mkdir -p "$DEST/bin" "$DEST/data"
for exe in cu cu-mcp cu-testbench; do
  /bin/cp -f "$BIN/$exe" "$DEST/bin/$exe"
done
/bin/cp -f core/data/README.md core/data/*.bin core/data/*.txt "$DEST/data/" 2>/dev/null || true

# 有名为“Nerdle Dev”的本地签名证书时用它签名：重装后系统仍认得是同一个程序，不必重新授权；否则 ad-hoc 签名
IDENTITY="-"
if /usr/bin/security find-identity -v -p codesigning 2>/dev/null | /usr/bin/grep -q "Nerdle Dev"; then
  IDENTITY="Nerdle Dev"
fi
for exe in cu cu-mcp cu-testbench; do
  /usr/bin/codesign --force --sign "$IDENTITY" --identifier "org.nerdle.$exe" "$DEST/bin/$exe" >/dev/null
done
echo "已安装到：$DEST/bin（签名：$IDENTITY）"

MCP="$DEST/bin/cu-mcp"
for a in "$@"; do
  case "$a" in
    --register-claude)
      if command -v claude >/dev/null; then
        claude mcp add --scope user nerdle-computer-use -- "$MCP" && echo "已在 Claude Code 中注册 nerdle-computer-use"
      else
        echo "没有找到 claude 命令，跳过注册" >&2
      fi
      ;;
    --register-codex)
      CFG="$HOME/.codex/config.toml"
      mkdir -p "$HOME/.codex"
      if [[ -f "$CFG" ]] && /usr/bin/grep -q "mcp_servers.nerdle-computer-use" "$CFG"; then
        echo "$CFG 中已有 nerdle-computer-use，未改动"
      else
        printf '\n[mcp_servers.nerdle-computer-use]\ncommand = "%s"\nargs = []\nstartup_timeout_sec = 20\ntool_timeout_sec = 120\n' "$MCP" >> "$CFG"
        echo "已追加到 $CFG"
      fi
      ;;
  esac
done

cat <<TIP

下一步：
  1. 在“系统设置 › 隐私与安全性”中，为启动 cu-mcp 的 App（终端 / Codex / Claude）开启“辅助功能”和“录屏与系统录音”。
     （权限记在宿主 App 名下；可先运行 "$DEST/bin/cu" permissions --request 触发提示。）
  2. Claude Code：claude mcp add --scope user nerdle-computer-use -- "$MCP"
     或安装插件：/plugin marketplace add $PROJECT_ROOT/plugins  然后  /plugin install nerdle-computer-use@nerdle
  3. Codex：把 codex/config.toml.example 的内容加入 ~/.codex/config.toml（或运行本脚本加 --register-codex）。
TIP
