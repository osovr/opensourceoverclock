#!/usr/bin/env bash
# Game streaming end to end: real server, stand-in engine (real AV1), real page in Chromium. Needs python3 and Playwright.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; root="$here/../.."
out="${OUT:-${TMPDIR:-/tmp}/osovr_play}"; mkdir -p "$out"
cd "$root" && python3 tools/make_csp.py
g++ -std=c++17 -O1 -fshort-wchar -fpermissive -w -g -fsanitize=address,undefined '-D__declspec(x)=' '-D__cdecl=' \
    -I"$root/src" "$here/server_test.cpp" -o "$out/server_test" -lpthread
python3 "$here/play_check.py" "$out"
