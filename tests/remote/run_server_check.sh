#!/usr/bin/env bash
# The real remote monitoring server (src/remote_win.cpp) on Linux, through tests/remote/server_test.cpp, driven
# with HTTP requests (keys, routes, headers, idle and slow connections, an address it must turn away) and the
# phone dashboard in Chromium. Needs python3 and Playwright. Pictures go to $OUT (default: a temp folder).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; root="$here/../.."
out="${OUT:-${TMPDIR:-/tmp}/osovr_server}"; mkdir -p "$out"
g++ -std=c++17 -fshort-wchar -fpermissive -w -g -fsanitize=address,undefined '-D__declspec(x)=' '-D__cdecl=' \
    -I"$root/src" "$here/server_test.cpp" -o "$out/server_test" -lpthread
cd "$root"
python3 "$here/server_check.py" "$out"
