#!/usr/bin/env bash
# The real Tailscale Funnel worker (src/funnel_win.cpp) on Linux, through tests/remote/funnel_test.cpp, against a
# stand-in for tailscale.exe (fake_tailscale.py): not installed, signed out, first-time approval, on, off,
# something else already shared, a moved port, failures, cancelling while waiting, and closing OSOVR.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; root="$here/../.."
out="${OUT:-${TMPDIR:-/tmp}/osovr_funnel}"; rm -rf "$out"; mkdir -p "$out"
g++ -std=c++17 -fshort-wchar -fpermissive -w -g -fsanitize=address,undefined '-D__declspec(x)=' '-D__cdecl=' \
    -I"$root/src" "$here/funnel_test.cpp" -o "$out/funnel_test" -lpthread
cd "$root"
ASAN_OPTIONS=detect_leaks=0 "$out/funnel_test" "$out/run"
