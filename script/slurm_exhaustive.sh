#!/usr/bin/env bash
# 在 Slurm 集群上分片全量计算开局库。在登录节点运行：只编译和提交作业，不在登录节点计算。
#
# 用法：script/slurm_exhaustive.sh [K] [分片数] [每片核数] [轮数]
#   K         联合计算的第 1 手个数（默认 100）
#   分片数    同时运行的作业数（默认 4）；分片数 × 每片核数 不要超过账号的 CPU 限额（256）
#   每片核数  每个作业的 CPU 数（默认 64；单个节点 128 核，64 核的作业更容易排上）
#   轮数      每个分片连续提交几轮（默认 2）；每轮最长 TIME，后一轮依赖前一轮并自动续跑
# 最后再提交一个汇总作业，生成 <状态目录>/book10.bin 和报告。作业总数 = 分片数 × 轮数 + 1（限额 16）。
#
# 环境变量：
#   PARTITION=P107-A100   分区（默认用集群默认分区）
#   TIME=12:00:00         每个作业的时长上限
#   STATE=目录            状态目录（默认 exhaustive<LEN>，不同 K 共用以便复用已算的部分，须在计算节点也能访问的共享盘上）
#   LEN=10
#   ESTIMATE=1            不提交正式作业，只用 srun 在一个计算节点上测速（约 2 分钟）
#
# 时间到时 Slurm 提前 5 分钟发 SIGTERM，程序保存已完成的部分后退出；之后再运行本脚本即可接着算。
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
K="${1:-100}"
SHARDS="${2:-4}"
CPUS="${3:-64}"
ROUNDS="${4:-2}"
LEN="${LEN:-10}"
TIME="${TIME:-12:00:00}"
STATE="${STATE:-$ROOT/exhaustive${LEN}}"
MEM_MB=$((CPUS * 128 + 2048)) # 实测每线程约 104 MB
PART=()
if [ -n "${PARTITION:-}" ]; then PART=(-p "$PARTITION"); fi

JOBS=$((SHARDS * ROUNDS + 1))
if [ "$JOBS" -gt 16 ]; then
  echo "作业数 ${JOBS} 超过提交上限 16：减少分片数或轮数" >&2
  exit 2
fi

# 不用 -march=native：登录节点和计算节点的 CPU 可能不同
make -B -C terminal CFLAGS="-O3" >/dev/null
BIN="$ROOT/terminal/nerdle"

if [ "${ESTIMATE:-0}" = "1" ]; then
  exec srun ${PART[@]+"${PART[@]}"} -c "$CPUS" --mem="${MEM_MB}M" -t 00:20:00 \
    "$BIN" --batch book --estimate --len "$LEN" --joint "$K" --threads "$CPUS"
fi

mkdir -p "$STATE/slurm"
CMD="$BIN --batch book --exhaustive --len $LEN --joint $K --state $STATE --threads $CPUS"
submit() { # 其余参数原样交给 sbatch；输出作业号
  sbatch --parsable ${PART[@]+"${PART[@]}"} -c "$CPUS" --mem="${MEM_MB}M" -t "$TIME" --signal=B:TERM@300 \
    -o "$STATE/slurm/%x-%j.out" "$@" | cut -d';' -f1
}

declare -a PREV
LAST=""
for ((r = 1; r <= ROUNDS; r++)); do
  for ((s = 0; s < SHARDS; s++)); do
    DEP=()
    if [ -n "${PREV[$s]:-}" ]; then DEP=(--dependency="afterany:${PREV[$s]}"); fi
    ID=$(submit ${DEP[@]+"${DEP[@]}"} -J "nerdle-s$s-r$r" --wrap "exec $CMD --shard $s/$SHARDS")
    PREV[$s]=$ID
    echo "第 ${r} 轮 分片 ${s}/${SHARDS}：作业 ${ID}"
  done
done
for ((s = 0; s < SHARDS; s++)); do LAST="$LAST:${PREV[$s]}"; done
MID=$(submit --dependency="afterany$LAST" -J nerdle-merge --wrap "exec $CMD")
echo "汇总：作业 ${MID}（全部分片结束后运行）"
echo
echo "查看：squeue -u \$USER；日志：${STATE}/slurm/；产物：${STATE}/book${LEN}.bin"
echo "如果汇总作业结束时仍未算完，再运行一次同样的命令即可续跑。"
