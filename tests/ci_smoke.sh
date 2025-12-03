#!/usr/bin/env bash
# CI smoke test: bring up a Name Server + Storage Server (from whatever build
# is currently present - normal, ASan, or TSan) and drive a short client
# session that touches CREATE / WRITE / READ / ADDACCESS / EXEC / DELETE.
# Under a sanitizer build this exercises those paths with the sanitizer
# active; a sanitizer report makes the sanitizer binary exit non-zero, which
# this script surfaces.
#
# Usage: tests/ci_smoke.sh
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

NM_PORT=${NM_PORT:-8300}
SS_PORT=${SS_PORT:-8400}
DATA_DIR="data/ci_ss"
export NM_IP=127.0.0.1
export NM_PORT
export ASAN_OPTIONS="detect_leaks=0:abort_on_error=1"
export TSAN_OPTIONS="halt_on_error=1:exitcode=66"

# GitHub runners keep ASLR on; sanitizer runtimes need it off. setarch -R
# provides that; harmless for a normal build.
RUN=""
if command -v setarch >/dev/null 2>&1; then
    RUN="setarch $(uname -m) -R"
fi

fail=0
cleanup() {
    [ -n "${SS_PID:-}" ] && kill -9 "$SS_PID" 2>/dev/null
    [ -n "${NM_PID:-}" ] && kill -9 "$NM_PID" 2>/dev/null
    rm -rf "$DATA_DIR"
}
trap cleanup EXIT

rm -rf "$DATA_DIR"; mkdir -p "$DATA_DIR" logs

$RUN ./nameserver -ip 127.0.0.1 -port "$NM_PORT" >logs/ci_nm.log 2>&1 &
NM_PID=$!
sleep 2
$RUN ./storageserver SS_CI 127.0.0.1 "$NM_PORT" "$SS_PORT" "$DATA_DIR" >logs/ci_ss.log 2>&1 &
SS_PID=$!
sleep 2

out="$(printf 'ci_user\nCREATE hello.txt\nWRITE hello.txt 0\n0 hello world.\nETIRW\nREAD hello.txt\nADDACCESS -R hello.txt bob\nEXEC hello.txt\nINFO hello.txt\nDELETE hello.txt\nQUIT\n' \
    | timeout 30 $RUN ./client 2>&1)"

echo "$out"

grep -q "File created successfully" <<< "$out" || { echo "SMOKE FAIL: CREATE"; fail=1; }
grep -q "hello world"              <<< "$out" || { echo "SMOKE FAIL: READ"; fail=1; }
grep -q "Access granted"           <<< "$out" || { echo "SMOKE FAIL: ADDACCESS"; fail=1; }
grep -q "deleted successfully"     <<< "$out" || { echo "SMOKE FAIL: DELETE"; fail=1; }

# Give the servers a moment, then check for sanitizer reports in their logs.
sleep 1
if grep -qiE "runtime error|AddressSanitizer|ThreadSanitizer|LeakSanitizer" logs/ci_nm.log logs/ci_ss.log; then
    echo "SMOKE FAIL: sanitizer reported an issue"
    grep -iE "runtime error|Sanitizer" logs/ci_nm.log logs/ci_ss.log | head -20
    fail=1
fi

if [ "$fail" -eq 0 ]; then
    echo "CI smoke test PASSED"
else
    echo "CI smoke test FAILED"
fi
exit $fail
