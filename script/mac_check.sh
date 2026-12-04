#!/usr/bin/env bash
# Mac 一键构建与自检。结果写到 reports/mac/latest/（summary.md + 各步日志），共享目录另一端可直接读取。
#   ./script/mac_check.sh            构建原生 App、Swift 测试、C 核心与在线学习测试、终端版自检
#   ./script/mac_check.sh --train    另外训练 ML 模型（ML-1/2/3，Mac 上约 30–60 分钟）
set -uo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/build_env.sh"
cd "$PROJECT_ROOT"

TRAIN=0
for a in "$@"; do
  case "$a" in
    --train) TRAIN=1 ;;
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

step 01-swift-build xcrun swift build --package-path macOS -c release
step 02-swift-test xcrun swift test --package-path macOS
step 03-core-test bash -c "make -C core test && make -C core test-learn"
step 04-terminal bash -c "make -C terminal && ./terminal/nerdle --batch selftest"

if [[ $TRAIN == 1 ]]; then
  step 07-ml-fit-f ./script/py.sh python -m nerdle_ml.fit_f --len 10 --games 8000 --rounds 2
  step 08-ml-value ./script/py.sh python -m nerdle_ml.value_iter --len 10 --iters 6 --games 10000
  step 09-ml-ppo ./script/py.sh python -m nerdle_ml.ppo --len 10 --rounds 12 --episodes 2000
  step 10-ml-evaluate ./script/py.sh python -m nerdle_ml.evaluate --len 10 --sample 10000
fi

{
  echo
  if [[ $FAILS == 0 ]]; then echo "**全部通过**"; else echo "**失败 $FAILS 项**"; fi
} >> "$SUMMARY"
echo
echo "报告：$SUMMARY"
[[ $FAILS == 0 ]]
