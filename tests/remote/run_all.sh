#!/usr/bin/env bash
# Every check that needs no Windows: unit tests, the real server driven over HTTP (plus the phone page in Chromium),
# the phone page against a stand-in PC, and the Tailscale Funnel worker. Run from source/.  Takes about three minutes.
set -u
cd "$(dirname "$0")/../.."
rc=0
bash tests/run_tests.sh | tail -2 || rc=1
for s in run_server_check run_dash_check run_funnel_check; do echo "== $s"; bash "tests/remote/$s.sh" 2>&1 | grep -E '^(FAIL|[0-9]+ failures|[0-9]+ checks)' ; [ "${PIPESTATUS[0]}" = 0 ] || rc=1; done
exit $rc
