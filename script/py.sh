#!/usr/bin/env bash
# 在本机的 Python 环境里运行命令（uv 管理）。
# 项目目录在 Mac 与虚拟机之间共享，虚拟环境不能放在项目里，所以放到本机缓存目录。
#   ./script/py.sh python -m nerdle_ml.fit_f --len 10
#   NERDLE_EXTRAS="ml viz dev" ./script/py.sh pytest
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ "$(uname -s)" == "Darwin" ]]; then
  BASE="$HOME/Library/Caches/Nerdle"
else
  BASE="${XDG_CACHE_HOME:-$HOME/.cache}/nerdle"
fi
export PYTHONUNBUFFERED=1
export UV_PROJECT_ENVIRONMENT="$BASE/venv-$(uname -s)-$(uname -m)"
EXTRAS=()
for e in ${NERDLE_EXTRAS:-ml dev}; do EXTRAS+=(--extra "$e"); done
make -s -C "$ROOT/core" >/dev/null
cd "$ROOT"
exec uv run --quiet "${EXTRAS[@]}" "$@"
