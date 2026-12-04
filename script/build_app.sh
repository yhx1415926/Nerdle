#!/usr/bin/env bash
# Build only the local Nerdle app. One build job by default; no training or benchmarks.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CONFIG="${NERDLE_APP_CONFIG:-release}"
JOBS="${NERDLE_BUILD_JOBS:-1}"
DEBUG_INFO="${NERDLE_DEBUG_INFO:-none}"
OUT="${NERDLE_APP_OUTPUT:-$ROOT/dist/Nerdle.app}"
CACHE="${NERDLE_SWIFT_CACHE:-$ROOT/macOS/.build/cache}"
mkdir -p "$CACHE/modules" "$CACHE/packages"
export CLANG_MODULE_CACHE_PATH="$CACHE/modules"
export SWIFTPM_MODULECACHE_OVERRIDE="$CACHE/modules"
export MACOSX_DEPLOYMENT_TARGET=14.0
swift build --package-path "$ROOT/macOS" --disable-sandbox --cache-path "$CACHE/packages" -debug-info-format "$DEBUG_INFO" -c "$CONFIG" -j "$JOBS" --product NerdleApp
BIN="$(swift build --package-path "$ROOT/macOS" --disable-sandbox --cache-path "$CACHE/packages" -c "$CONFIG" --show-bin-path)"
mkdir -p "$OUT/Contents/MacOS" "$OUT/Contents/Resources/Data" "$OUT/Contents/Resources/Reports"
cp "$BIN/NerdleApp" "$OUT/Contents/MacOS/NerdleApp"
cp "$ROOT/core/data/README.md" "$OUT/Contents/Resources/Data/"
for file in "$ROOT"/core/data/*.bin "$ROOT"/core/data/*.txt; do
  [[ -f "$file" ]] || continue
  [[ "$file" == *.tmp.bin || "$file" == *.round*.txt ]] && continue
  cp "$file" "$OUT/Contents/Resources/Data/"
done
for file in "$ROOT"/docs/data/*.json; do [[ -f "$file" ]] && cp "$file" "$OUT/Contents/Resources/Reports/"; done
cat > "$OUT/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>NerdleApp</string>
<key>CFBundleIdentifier</key><string>org.nerdle.local</string>
<key>CFBundleName</key><string>Nerdle</string>
<key>CFBundleDisplayName</key><string>Nerdle</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>1.0</string>
<key>CFBundleVersion</key><string>1</string>
<key>LSMinimumSystemVersion</key><string>14.0</string>
<key>NSHighResolutionCapable</key><true/>
<key>NSPrincipalClass</key><string>NSApplication</string>
<key>CFBundleIconFile</key><string>AppIcon</string>
<key>NSHumanReadableCopyright</key><string>Nerdle local project</string>
<key>NSAppleEventsUsageDescription</key><string>官网演示需要控制 Google Chrome：读取 nerdlegame.com 上的棋盘并按下网页键盘。</string>
</dict></plist>
PLIST
ICON_WORK="$(mktemp -d "${TMPDIR:-/tmp}/nerdle-icon.XXXXXX")"
trap 'rm -rf "$ICON_WORK"' EXIT
swift "$ROOT/script/make_app_icon.swift" "$ICON_WORK/icon.png"
mkdir "$ICON_WORK/AppIcon.iconset"
for SIZE in 16 32 128 256 512; do
  sips -z "$SIZE" "$SIZE" "$ICON_WORK/icon.png" --out "$ICON_WORK/AppIcon.iconset/icon_${SIZE}x${SIZE}.png" >/dev/null
  DOUBLE=$((SIZE*2))
  sips -z "$DOUBLE" "$DOUBLE" "$ICON_WORK/icon.png" --out "$ICON_WORK/AppIcon.iconset/icon_${SIZE}x${SIZE}@2x.png" >/dev/null
done
python3 - "$ICON_WORK/AppIcon.iconset" "$OUT/Contents/Resources/AppIcon.icns" <<'PYICON'
import struct,sys
from pathlib import Path
folder=Path(sys.argv[1]);chunks=[]
for kind,name in [(b'icp4','icon_16x16.png'),(b'icp5','icon_32x32.png'),(b'icp6','icon_32x32@2x.png'),(b'ic07','icon_128x128.png'),(b'ic08','icon_256x256.png'),(b'ic09','icon_512x512.png'),(b'ic10','icon_512x512@2x.png')]:
    png=(folder/name).read_bytes();chunks.append(kind+struct.pack('>I',len(png)+8)+png)
payload=b''.join(chunks);Path(sys.argv[2]).write_bytes(b'icns'+struct.pack('>I',len(payload)+8)+payload)
PYICON
codesign --force --sign - "$OUT"
printf 'App: %s\n' "$OUT"
