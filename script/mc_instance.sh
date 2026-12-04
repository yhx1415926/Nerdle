#!/bin/sh
# 从 HMCL 的 26.3-Fabric 实例复制出独立的 26.3-Nerdle 实例（版本隔离：模组与存档互不影响）。
# 用法：script/mc_instance.sh [源实例名] [新实例名]
set -eu
MC="${MC_DIR:-$HOME/Library/Application Support/minecraft}"
SRC="${1:-26.3-Fabric}"
DST="${2:-26.3-Nerdle}"
V="$MC/versions"

[ -f "$V/$SRC/$SRC.json" ] || { echo "找不到源实例：${V}/${SRC}" >&2; exit 1; }
if [ -e "$V/$DST" ]; then
    echo "实例已存在，跳过：${V}/${DST}"
    exit 0
fi

cp -R "$V/$SRC" "$V/$DST"
mv "$V/$DST/$SRC.json" "$V/$DST/$DST.json"
[ -f "$V/$DST/$SRC.jar" ] && mv "$V/$DST/$SRC.jar" "$V/$DST/$DST.jar"
# 只复制模组目录与版本文件；存档、配置等运行时目录如果被复制过来也一并清掉，让新实例从零开始
for d in saves logs crash-reports screenshots; do rm -rf "$V/$DST/$d"; done

python3 - "$V/$DST/$DST.json" "$DST" <<'PY'
import json, sys
path, name = sys.argv[1], sys.argv[2]
with open(path, encoding="utf-8") as f:
    d = json.load(f)
d["id"] = name
if "jar" in d:
    d["jar"] = name
with open(path, "w", encoding="utf-8") as f:
    json.dump(d, f, ensure_ascii=False, indent=2)
PY

echo "已创建实例：${V}/${DST}（在 HMCL 中刷新版本列表即可看到）"
