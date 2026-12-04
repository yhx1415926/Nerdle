#!/bin/sh
# 构建 Nerdle 模组并装进 HMCL 的 26.3-Nerdle 实例（不存在时先从 26.3-Fabric 复制）。
# 用法：script/install_minecraft.sh [实例名]
set -eu
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MC="${MC_DIR:-$HOME/Library/Application Support/minecraft}"
INSTANCE="${1:-26.3-Nerdle}"

# Minecraft 26.3 需要 Java 25+；优先使用已安装的 JDK 26/25
if [ -z "${JAVA_HOME:-}" ] || ! "$JAVA_HOME/bin/java" -version 2>&1 | grep -qE 'version "(2[5-9]|[3-9][0-9])'; then
    JAVA_HOME="$(/usr/libexec/java_home -v 25+ 2>/dev/null || true)"
    [ -n "$JAVA_HOME" ] || { echo "需要 JDK 25 或更新版本" >&2; exit 1; }
    export JAVA_HOME
fi

"$ROOT/script/mc_instance.sh" 26.3-Fabric "$INSTANCE"
(cd "$ROOT/minecraft" && ./gradlew build --console=plain -q)

JAR="$(ls "$ROOT"/minecraft/build/libs/nerdle-mc-*.jar | grep -v sources | head -1)"
MODS="$MC/versions/$INSTANCE/mods"
mkdir -p "$MODS"
rm -f "$MODS"/nerdle-mc-*.jar
cp "$JAR" "$MODS/"
echo "已安装：${MODS}/$(basename "$JAR")"
echo "在 HMCL 中选择实例 ${INSTANCE} 启动；游戏内按 N 打开 Nerdle，或输入 /nerdle 查看世界棋盘命令。"
