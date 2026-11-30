#!/usr/bin/env bash
# Renders res/dash.html the way a phone sees it: two pretend PCs (Python servers with OSOVR's routes, key
# check, CORS and page headers, answering with JSON from the real lv_json), screenshots by Playwright.
# Needs python3 and Playwright with Chromium. Pictures go to $OUT (default: a temp folder).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; root="$here/../.."
out="${OUT:-${TMPDIR:-/tmp}/osovr_dash}"; mkdir -p "$out"
g++ -std=c++17 -fshort-wchar -I"$root/src" "$here/mock_live.cpp" -o "$out/mock_live"
"$out/mock_live" 0 > "$out/pc0.json"; "$out/mock_live" 1 > "$out/pc1.json"
python3 "$here/dash_check.py" "$root" "$out"
