#!/usr/bin/env bash
# Runs the portable unit tests (SMBIOS parsing, formatting, CPU naming, fan logic) on Linux with sanitizers.
set -euo pipefail
cd "$(dirname "$0")/.."
out="${TMPDIR:-/tmp}/sit_tests"
g++ -std=c++17 -fshort-wchar -fsanitize=address,undefined -g -Isrc tests/test_main.cpp src/hwportable.cpp -o "$out"
"$out"

# Vendor structure layouts against the vendors' own headers, when their SDK checkouts are present
# (github.com/intel/drivers.gpu.control-library and github.com/GPUOpen-LibrariesAndSDKs/display-library).
IGCL="${IGCL_INCLUDE:-/home/claude/intel/drivers.gpu.control-library/include}"
ADL="${ADL_INCLUDE:-/home/claude/gpuopen-librariesandsdks/display-library/include}"
if [ -f "$IGCL/igcl_api.h" ] && [ -f "$ADL/adl_sdk.h" ]; then
  g++ -std=c++17 -fshort-wchar -w -Isrc -I"$IGCL" -I"$ADL" tests/vendor_layout.cpp -o "${TMPDIR:-/tmp}/vendor_layout"
  "${TMPDIR:-/tmp}/vendor_layout"
else
  echo "vendor layout check skipped (SDK headers not found)"
fi
