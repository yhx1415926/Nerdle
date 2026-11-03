#!/usr/bin/env bash
# 被其它脚本 source：决定 Swift 构建产物放在哪里，并导出模块缓存路径。（改编自 ThreeBodyCalendar）
#
# Clang 模块缓存与索引用原子重命名发布文件，SMB/NFS/AFP 共享卷对此支持不可靠
# （"File exists"、"Resource busy"、"could not build module"）。项目在这类卷上时，构建目录改到本机；
# 也可用 NERDLE_BUILD_DIR 自行指定。

PROJECT_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

is_network_volume() {
  local mount_point
  mount_point="$(/bin/df -P "$1" 2>/dev/null | /usr/bin/tail -1 | /usr/bin/sed -E 's/^([^ ]+ +){5}//')"
  [[ -n "$mount_point" ]] || return 1
  /sbin/mount | /usr/bin/grep -F " on $mount_point (" | /usr/bin/grep -Eq '\((smbfs|nfs|afpfs|webdav)'
}

if [[ -n "${NERDLE_BUILD_DIR:-}" ]]; then
  BUILD_ROOT="$NERDLE_BUILD_DIR"
elif is_network_volume "$PROJECT_ROOT"; then
  PROJECT_KEY="$(printf '%s' "$PROJECT_ROOT" | /usr/bin/shasum | /usr/bin/cut -c1-12)"
  BUILD_ROOT="$HOME/Library/Caches/Nerdle/build-$PROJECT_KEY"
  echo "项目位于网络卷，构建目录改用本机：$BUILD_ROOT" >&2
else
  BUILD_ROOT="$PROJECT_ROOT/.build"
fi

# 网络卷上 macOS 会为带扩展属性的文件生成 AppleDouble（._*）文件；._*.swift / ._*.c 会被当成源码编译，先清掉
/usr/bin/find "$PROJECT_ROOT/Sources" "$PROJECT_ROOT/Tests" "$PROJECT_ROOT/core" -name '._*' -type f -delete 2>/dev/null || true

mkdir -p "$BUILD_ROOT/module-cache" "$BUILD_ROOT/swiftpm-cache"
export CLANG_MODULE_CACHE_PATH="$BUILD_ROOT/module-cache"
export SWIFTPM_MODULECACHE_OVERRIDE="$BUILD_ROOT/module-cache"
export SWIFT_MODULECACHE_PATH="$BUILD_ROOT/module-cache"
SWIFT_BUILD_ARGS=(--disable-sandbox --disable-index-store --scratch-path "$BUILD_ROOT" --cache-path "$BUILD_ROOT/swiftpm-cache")
