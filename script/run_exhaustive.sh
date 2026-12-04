#!/usr/bin/env bash
# 全量计算开局库（第 1 步全部猜测 × 全部答案；第 2 步对前 K 个第 1 手各自全量计算）。
# 中断（Ctrl-C、断线、重启）后重新运行同一命令即可从状态目录续跑。
#
# 用法：script/run_exhaustive.sh [K]
#   K        联合计算的第 1 手个数，默认 100；0 = 只算 E4 第 1 名（模式 A）
# 环境变量：
#   LEN=10        等式长度
#   THREADS=0     线程数，0 = 全部 CPU
#   STATE=目录    状态目录，默认 exhaustive<LEN>（不同 K 共用）
#   ESTIMATE=1    只抽样测速并外推耗时，不做全量
# 建议在 tmux / screen 或 nohup 下运行；日志追加到 <状态目录>/run.log。
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
K="${1:-100}"
LEN="${LEN:-10}"
THREADS="${THREADS:-0}"
STATE="${STATE:-exhaustive${LEN}}"

CFLAGS="-O3 ${MARCH:-}"   # 在同一台机器上编译和运行时可设 MARCH=-march=native
make -B -C terminal CFLAGS="$CFLAGS" >/dev/null

if [ "${ESTIMATE:-0}" = "1" ]; then
  exec ./terminal/nerdle --batch book --estimate --len "$LEN" --joint "$K" --threads "$THREADS"
fi

mkdir -p "$STATE"
{
  echo "==== $(date '+%F %T')  $(uname -srm)  CPU $(getconf _NPROCESSORS_ONLN)  K=$K"
  ./terminal/nerdle --batch book --exhaustive --len "$LEN" --joint "$K" --threads "$THREADS" --state "$STATE"
} 2>&1 | tee -a "$STATE/run.log"
