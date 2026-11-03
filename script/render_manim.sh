#!/usr/bin/env bash
# 渲染 Manim（3Blue1Brown 的 ManimGL）讲解动画。
#   ./script/render_manim.sh [场景名|all] [l|m|h]      l=480p 预览，m=720p，h=1080p
# 视频输出到 manim/out/。首次运行会安装 viz 依赖（manimgl、imageio-ffmpeg）。不需要 LaTeX。
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SCENE="${1:-all}"
case "${2:-l}" in
  l) Q=(-l) ;;
  m) Q=(-m) ;;
  h) Q=(--hd) ;;
  *) echo "画质只能是 l、m、h" >&2; exit 2 ;;
esac
ALL=(RulesScene DictionaryScene InformationScene ReplayScene Replay8Scene ExpectedScoreScene LearningScene ComputerUseScene)
if [[ "$SCENE" == "all" ]]; then SCENES=("${ALL[@]}"); else SCENES=("$SCENE"); fi

export NERDLE_EXTRAS="ml viz"
"$ROOT/script/py.sh" python manim/prepare_data.py

# 没有系统 ffmpeg 时用 imageio-ffmpeg 自带的
if ! command -v ffmpeg >/dev/null; then
  FF="$("$ROOT/script/py.sh" python -c 'import imageio_ffmpeg; print(imageio_ffmpeg.get_ffmpeg_exe())')"
  mkdir -p "$ROOT/manim/.bin"
  ln -sf "$FF" "$ROOT/manim/.bin/ffmpeg"
  export PATH="$ROOT/manim/.bin:$PATH"
fi

mkdir -p "$ROOT/manim/out"
for s in "${SCENES[@]}"; do
  echo "== 渲染 $s"
  if ! "$ROOT/script/py.sh" manimgl manim/scenes/nerdle_scenes.py "$s" -w "${Q[@]}" --video_dir manim/out; then
    echo "（--video_dir 不被支持，改用默认输出目录）" >&2
    "$ROOT/script/py.sh" manimgl manim/scenes/nerdle_scenes.py "$s" -w "${Q[@]}"
  fi
done
echo "完成：$ROOT/manim/out"
