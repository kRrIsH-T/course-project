#!/usr/bin/env bash
# Concurrency stress: launches many clients simultaneously all hammering
# CREATE / DELETE / ADDACCESS against the SAME Name Server + Storage Server.
# Intended to be run against a ThreadSanitizer build (`make tsan`) so any
# data race on the shared NM/SS state is reported; also usable against a
# normal build to check it simply doesn't crash.
#
# Usage: NM_PORT=8094 SS_PORT=8194 tests/concurrency_test.sh
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

NM_PORT=${NM_PORT:-8094}
SS_PORT=${SS_PORT:-8194}
CLIENTS=${CLIENTS:-12}
DATA_DIR="data/conc_ss"
export NM_IP=127.0.0.1
export NM_PORT
# TSan writes a report to stderr and exits non-zero; capture it.
export TSAN_OPTIONS="halt_on_error=0 exitcode=99"

cleanup() {
    [ -n "${SS_PID:-}" ] && kill -9 "$SS_PID" 2>/dev/null
    [ -n "${NM_PID:-}" ] && kill -9 "$NM_PID" 2>/dev/null
    rm -rf "$DATA_DIR"
}
trap cleanup EXIT

rm -rf "$DATA_DIR"; mkdir -p "$DATA_DIR" logs

# ThreadSanitizer is incompatible with ASLR on modern Linux kernels (it needs
# a fixed shadow-memory layout), so disable ASLR for the server processes via
# `setarch -R`. Harmless on a non-TSan build.
RUN="setarch $(uname -m) -R"
command -v setarch >/dev/null 2>&1 || RUN=""

$RUN ./nameserver -ip 127.0.0.1 -port "$NM_PORT" 2>logs/tsan_nm.log &
NM_PID=$!
sleep 1
$RUN ./storageserver SS_CONC 127.0.0.1 "$NM_PORT" "$SS_PORT" "$DATA_DIR" 2>logs/tsan_ss.log &
SS_PID=$!
sleep 1

echo "Launching $CLIENTS concurrent clients ..."
for c in $(seq 1 "$CLIENTS"); do
    {
        f="file_${c}.txt"
        printf 'user%s\nCREATE %s\nADDACCESS -R %s other%s\nADDACCESS -W %s friend%s\nWRITE %s 0\n0 hello from %s.\nETIRW\nDELETE %s\nQUIT\n' \
            "$c" "$f" "$f" "$c" "$f" "$c" "$f" "$c" "$f" | $RUN ./client >/dev/null 2>&1
    } &
done
wait
echo "All clients finished."

sleep 1
# Graceful SIGINT so the servers run their real shutdown path (which TSan
# then also gets to vet); fall back to SIGKILL if they linger.
kill -INT "$SS_PID" "$NM_PID" 2>/dev/null
sleep 2
kill -9 "$SS_PID" "$NM_PID" 2>/dev/null
SS_PID=""; NM_PID=""

races=0
if grep -q "ThreadSanitizer" logs/tsan_nm.log logs/tsan_ss.log 2>/dev/null; then
    echo "!! ThreadSanitizer reported data races:"
    grep -A2 "WARNING: ThreadSanitizer" logs/tsan_nm.log logs/tsan_ss.log | head -40
    races=1
else
    echo "No ThreadSanitizer warnings in server logs."
fi

trap - EXIT
rm -rf "$DATA_DIR"
exit $races
