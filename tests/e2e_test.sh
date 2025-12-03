#!/usr/bin/env bash
# End-to-end verification: starts a real Name Server + Storage Server and
# drives the actual client binary through scripted sessions, checking that
# observed behavior matches STRUCTURE.md and that the Phase 2 fixes hold.
#
# Usage: tests/e2e_test.sh        (run from repo root, after `make all`)
set -u

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

NM_PORT=${NM_PORT:-8090}
SS_PORT=${SS_PORT:-8190}
DATA_DIR="data/e2e_ss"
export NM_IP=127.0.0.1
export NM_PORT

pass=0; fail=0
# check <description> <expected substring> <actual output>
check() {
    local desc="$1" expect="$2" out="$3"
    if grep -qF "$expect" <<< "$out"; then
        echo "  PASS: $desc"
        pass=$((pass+1))
    else
        echo "  FAIL: $desc"
        echo "        expected to find: [$expect]"
        echo "        got: $(echo "$out" | grep -v 'INFO \[' | tr '\n' '|' | head -c 300)"
        fail=$((fail+1))
    fi
}
# check_absent <description> <string that must NOT appear> <actual output>
check_absent() {
    local desc="$1" bad="$2" out="$3"
    if grep -qF "$bad" <<< "$out"; then
        echo "  FAIL: $desc"; fail=$((fail+1))
    else
        echo "  PASS: $desc"; pass=$((pass+1))
    fi
}

cleanup() {
    [ -n "${SS_PID:-}" ] && kill "$SS_PID" 2>/dev/null
    [ -n "${NM_PID:-}" ] && kill "$NM_PID" 2>/dev/null
    wait 2>/dev/null
    rm -rf "$DATA_DIR"
}
trap cleanup EXIT

rm -rf "$DATA_DIR"; mkdir -p "$DATA_DIR" logs

echo "Starting Name Server on $NM_PORT ..."
./nameserver -ip 127.0.0.1 -port "$NM_PORT" >/dev/null 2>&1 &
NM_PID=$!
sleep 1

echo "Starting Storage Server on $SS_PORT ..."
./storageserver SS_E2E 127.0.0.1 "$NM_PORT" "$SS_PORT" "$DATA_DIR" >/dev/null 2>&1 &
SS_PID=$!
sleep 1

# Run a client session: client_session <username> <commands...>
client() {
    local user="$1"; shift
    { echo "$user"; printf '%s\n' "$@"; echo QUIT; } | ./client 2>/dev/null
}

echo
echo "== Core commands =="

check "CREATE returns success" "File created successfully" \
    "$(client alice 'CREATE notes.txt')"

check "VIEW lists owned file" "notes.txt" \
    "$(client alice 'VIEW')"

# WRITE sentence 0: build "Hello world." then read it back
client alice "WRITE notes.txt 0" "0 Hello world." "ETIRW" >/dev/null
check "READ shows written content" "Hello world" \
    "$(client alice 'READ notes.txt')"

info_out="$(client alice 'INFO notes.txt')"
check "INFO reports owner (served by NM)" "Owner:" "$info_out"
check "INFO reports word count" "Word Count" "$info_out"

# The file was empty before the WRITE, so after UNDO it is empty again -
# the SS reports success on the undo itself.
check "UNDO succeeds" "Undo successful" \
    "$(client alice 'UNDO notes.txt' 'READ notes.txt')"

echo
echo "== Access control =="
check "READ denied for non-authorized user" "Access denied" \
    "$(client bob 'READ notes.txt')"
check "owner can grant read access" "Access granted" \
    "$(client alice 'ADDACCESS -R notes.txt bob')"
# notes.txt is empty at this point (undone earlier), so we only assert that
# bob is no longer denied - the SS returns an OK response, not "Access denied".
check_absent "granted user is no longer denied" "Access denied" \
    "$(client bob 'READ notes.txt')"
check "non-owner cannot grant access" "Permission denied" \
    "$(client bob 'ADDACCESS -R notes.txt carol')"

echo
echo "== EXEC runs on the Name Server (spec) =="
# A file whose content is a shell command. The NM must execute it and pipe
# the output back. We look for a sentinel only the shell could produce.
client alice "CREATE cmd.txt" >/dev/null
client alice "WRITE cmd.txt 0" "0 echo E2E_EXEC_OK" "ETIRW" >/dev/null
check "EXEC output is piped to the client" "E2E_EXEC_OK" \
    "$(client alice 'EXEC cmd.txt')"

echo
echo "== Path traversal rejection (Phase 2 #6) =="
check "CREATE rejects '..' path" "Invalid filename" \
    "$(client mallory 'CREATE ../escape.txt')"
if [ -f "escape.txt" ]; then
    echo "  FAIL: traversal wrote outside data dir!"; fail=$((fail+1)); rm -f escape.txt
else
    echo "  PASS: no file escaped the data directory"; pass=$((pass+1))
fi

echo
echo "== ACL grows past the old fixed size of 10 (Phase 2 #5) =="
client alice "CREATE shared.txt" >/dev/null
grant_cmds=(); for i in $(seq 1 15); do grant_cmds+=("ADDACCESS -R shared.txt user$i"); done
client alice "${grant_cmds[@]}" >/dev/null
# If the ACL array overflowed we'd crash/deny; if it grew, user15 can read.
client alice "WRITE shared.txt 0" "0 grow." "ETIRW" >/dev/null
check "15th grantee has access (no fixed-10 overflow)" "grow" \
    "$(client user15 'READ shared.txt')"

echo
echo "== DELETE removes the file everywhere =="
check "owner can delete" "deleted successfully" \
    "$(client alice 'DELETE notes.txt')"
check "deleted file gone, others remain in global listing" "shared.txt" \
    "$(client alice 'VIEW -a')"
check_absent "deleted file absent from global listing" "notes.txt" \
    "$(client alice 'VIEW -a')"

echo
echo "========================================"
echo "E2E RESULTS: $pass passed, $fail failed"
echo "========================================"
[ "$fail" -eq 0 ]
