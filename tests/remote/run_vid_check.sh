#!/usr/bin/env bash
# The smooth (H.264) screen view end to end: real server, real encoder, real page in Chromium. Needs python3 and Playwright.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; root="$here/../.."
out="${OUT:-${TMPDIR:-/tmp}/osovr_vid}"; mkdir -p "$out"
cd "$root" && python3 tools/make_csp.py
g++ -std=c++17 -O1 -fshort-wchar -fpermissive -w -g -fsanitize=address,undefined '-D__declspec(x)=' '-D__cdecl=' \
    -I"$root/src" "$here/server_test.cpp" -o "$out/server_test" -lpthread
python3 "$here/vid_check.py" "$out"
