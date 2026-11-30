#!/usr/bin/env bash
# Renders every tab to PNG on Linux: compiles the real UI against recording GDI stubs and fake hardware,
# then rasterizes the recorded draw calls with render.py (needs Python 3 + Pillow + the Inter font).
# Usage: tests/preview/run_preview.sh [output-dir] [dpi-scale]
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="${1:-$here/shots}"; scale="${2:-1.0}"
mkdir -p "$out"
g++ -std=c++17 -fshort-wchar -fpermissive -w -g -fsanitize=address,undefined '-D__declspec(x)=' '-D__cdecl=' "-DOV_FONT_DIR=\"$here/../../res/fonts/\"" \
    -I"$here/../../src" "$here/preview.cpp" "$here/../../src/ui.cpp" "$here/../../src/hwportable.cpp" -o "$out/preview"
ASAN_OPTIONS=detect_leaks=0 "$out/preview" "$out" "$scale"
python3 "$here/render.py" "$out"
