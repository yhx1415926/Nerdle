#!/usr/bin/env bash
# Mac 一键构建与自检。结果写到 reports/mac/latest/（summary.md + 各步日志），共享目录另一端可直接读取。
#   ./script/mac_check.sh            构建、单元测试、C 核心测试、终端版自检、cu 自检、MCP 握手
#   ./script/mac_check.sh --e2e      另外启动 cu-testbench 做真实的点击/输入/截图/OCR/急停测试（需要授权）
#   ./script/mac_check.sh --train    另外训练 ML 模型（ML-1/2/3，Mac 上约 30–60 分钟）
#   ./script/mac_check.sh --render   另外渲染 Manim 讲解动画（低画质预览）
set -uo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/build_env.sh"
cd "$PROJECT_ROOT"

E2E=0; TRAIN=0; RENDER=0
for a in "$@"; do
  case "$a" in
    --e2e) E2E=1 ;;
    --train) TRAIN=1 ;;
    --render) RENDER=1 ;;
    *) echo "未知参数 $a" >&2; exit 2 ;;
  esac
done

OUT="$PROJECT_ROOT/reports/mac/latest"
rm -rf "$OUT"
mkdir -p "$OUT"
SUMMARY="$OUT/summary.md"
FAILS=0

{
  echo "# Mac 自检报告"
  echo
  echo "- 时间：$(date '+%Y-%m-%d %H:%M:%S')"
  echo "- 系统：$(sw_vers -productName) $(sw_vers -productVersion)（$(uname -m)）"
  echo "- Swift：$(xcrun swift --version 2>&1 | head -1)"
  echo "- 参数：$*"
  echo
} > "$SUMMARY"

step() {
  local name="$1"; shift
  local log="$OUT/$name.log"
  local t0=$SECONDS
  printf '== %-22s ' "$name"
  if "$@" > "$log" 2>&1; then
    echo "通过（$((SECONDS - t0)) 秒）"
    echo "- [通过] $name（$((SECONDS - t0)) 秒）" >> "$SUMMARY"
  else
    FAILS=$((FAILS + 1))
    echo "失败，见 $log"
    { echo "- [失败] $name（$((SECONDS - t0)) 秒，日志 $name.log）"; echo '```'; tail -40 "$log"; echo '```'; } >> "$SUMMARY"
  fi
}

step 01-swift-build xcrun swift build "${SWIFT_BUILD_ARGS[@]}" -c release
BIN="$(xcrun swift build "${SWIFT_BUILD_ARGS[@]}" -c release --show-bin-path 2>/dev/null)"
step 02-swift-test xcrun swift test "${SWIFT_BUILD_ARGS[@]}"
step 03-core-test make -C core test
step 04-terminal bash -c "make -C terminal && ./terminal/nerdle --batch selftest"
if [[ $E2E == 1 ]]; then
  step 05-cu-selftest-e2e "$BIN/cu" selftest --e2e --report "$OUT/cu-selftest.txt"
else
  step 05-cu-selftest "$BIN/cu" selftest --report "$OUT/cu-selftest.txt"
fi

mcp_check() {
  local req="$OUT/mcp-requests.jsonl" resp="$OUT/mcp-responses.jsonl"
  cat > "$req" <<'JSON'
{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-06-18","capabilities":{},"clientInfo":{"name":"mac_check","version":"1"}}}
{"jsonrpc":"2.0","method":"notifications/initialized"}
{"jsonrpc":"2.0","id":2,"method":"tools/list"}
{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"permissions","arguments":{}}}
{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"list_apps","arguments":{}}}
{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"nerdle_suggest","arguments":{"length":10,"history":[]}}}
{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"screenshot","arguments":{"max_width":640}}}
JSON
  "$BIN/cu-mcp" --no-overlay --no-approval < "$req" > "$resp"
  /usr/bin/python3 - "$resp" <<'PY'
import json, sys
lines = [json.loads(l) for l in open(sys.argv[1]) if l.strip()]
by = {m.get("id"): m for m in lines}
assert by[1]["result"]["protocolVersion"] == "2025-06-18", by[1]
tools = [t["name"] for t in by[2]["result"]["tools"]]
print("工具：", ", ".join(tools))
for need in ["screenshot", "click", "type_text", "ax_tree", "nerdle_suggest"]:
    assert need in tools, need
print("权限：", by[3]["result"]["content"][0]["text"])
print("推荐：", by[5]["result"]["content"][0]["text"].splitlines()[:3])
shot = by[6]["result"]
if shot.get("isError"):
    print("截图未成功（多半是缺少录屏权限）：", shot["content"][0]["text"])
else:
    kinds = [c["type"] for c in shot["content"]]
    assert "image" in kinds, kinds
    print("截图：", [c.get("text", "") for c in shot["content"] if c["type"] == "text"][0])
PY
}
step 06-mcp-handshake mcp_check

if [[ $TRAIN == 1 ]]; then
  step 07-ml-fit-f ./script/py.sh python -m nerdle_ml.fit_f --len 10 --games 8000 --rounds 2
  step 08-ml-value ./script/py.sh python -m nerdle_ml.value_iter --len 10 --iters 6 --games 10000
  step 09-ml-ppo ./script/py.sh python -m nerdle_ml.ppo --len 10 --rounds 12 --episodes 2000
  step 10-ml-evaluate ./script/py.sh python -m nerdle_ml.evaluate --len 10 --sample 10000
fi
if [[ $RENDER == 1 ]]; then
  step 11-manim ./script/render_manim.sh all l
fi

{
  echo
  if [[ $FAILS == 0 ]]; then echo "**全部通过**"; else echo "**失败 $FAILS 项**"; fi
  if [[ -f "$OUT/cu-selftest.txt" ]]; then echo; echo '## cu selftest'; echo '```'; cat "$OUT/cu-selftest.txt"; echo '```'; fi
} >> "$SUMMARY"
echo
echo "报告：$SUMMARY"
[[ $FAILS == 0 ]]
