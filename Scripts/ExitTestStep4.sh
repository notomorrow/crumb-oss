#!/usr/bin/env bash
# The exit test of build step 4, Checkout discipline, run against the real crumbd and crumb binaries with two users,
# each with their own CRUMB_CONFIG_FOLDER and workspace.
#
#   Scripts/ExitTestStep4.sh [crumb] [crumbd]
#
# 1. Both users check out a text file and change different lines. The first submits; the second's submit is refused
#    as out of date naming the file; the second syncs (the file is left as it is and marked needs-resolve), resolves
#    automatically and submits; a fresh sync in the first workspace has both edits.
# 2. The first user checks out an exclusive (binary) file; the second's checkout of it is refused naming the holder.
# 3. A file made writable by hand and edited without checkout is reported as hijacked by status, opened by reconcile,
#    and submitted.
#
# The binaries default to the build folder's Development output. Scratch files go under build/agent-resolve/ only and
# are removed at the end (set KEEP=1 to keep them).
set -u

REPO="$(cd "$(dirname "$0")/.." && pwd)"

find_binary() {
	local name="$1"
	for folder in "$REPO/build/agent-resolve/Development" "$REPO/build/macos/Development" "$REPO/build/linux/Development"; do
		if [[ -x "$folder/$name" ]]; then
			echo "$folder/$name"
			return
		fi
	done
}

CRUMB="${1:-$(find_binary crumb)}"
CRUMBD="${2:-$(find_binary crumbd)}"

if [[ ! -x "$CRUMB" || ! -x "$CRUMBD" ]]; then
	echo "crumb or crumbd was not found; pass their paths as the first and second arguments" >&2
	exit 2
fi

CRUMB="$(cd "$(dirname "$CRUMB")" && pwd)/$(basename "$CRUMB")"
CRUMBD="$(cd "$(dirname "$CRUMBD")" && pwd)/$(basename "$CRUMBD")"
SCRATCH="$REPO/build/agent-resolve/ExitTestStep4"
rm -rf "$SCRATCH"
mkdir -p "$SCRATCH"
ROOT="$SCRATCH/ServerRoot"
SERVER_LOG="$SCRATCH/crumbd.log"
SERVER_PID=""
FAILURES=0
RESULTS=()

cleanup() {
	if [[ -n "$SERVER_PID" ]] && kill -0 "$SERVER_PID" 2>/dev/null; then
		kill "$SERVER_PID" 2>/dev/null
		wait "$SERVER_PID" 2>/dev/null
	fi

	if [[ "${KEEP:-0}" != "1" ]]; then
		chmod -R u+w "$SCRATCH" 2>/dev/null
		rm -rf "$SCRATCH"
	fi
}
trap cleanup EXIT

report() {
	local verdict="$1"
	local text="$2"
	RESULTS+=("$verdict  $text")
	echo "$verdict  $text"

	if [[ "$verdict" != "PASS" ]]; then
		FAILURES=$((FAILURES + 1))
	fi
}

# Runs crumb as user one or two, in their workspace, keeping standard output and error in $SCRATCH/<name>.out/.err.
# Prints the exit code.
as_user() {
	local user="$1"
	local name="$2"
	shift 2
	local folder="$SCRATCH/Ws$user"
	(cd "$folder" && CRUMB_CONFIG_FOLDER="$SCRATCH/Config$user" "$CRUMB" "$@" >"$SCRATCH/$name.out" 2>"$SCRATCH/$name.err")
	echo $?
}

show() {
	sed 's/^/    /' "$SCRATCH/$1.out" "$SCRATCH/$1.err"
}

# Server root, depot, a second user, the server, and a login and workspace per user.
ADMIN_TOKEN="$("$CRUMBD" init -Root "$ROOT" | tail -n 1)"
"$CRUMBD" depot create Game -Root "$ROOT" >/dev/null || { echo "crumbd depot create failed" >&2; exit 1; }
"$CRUMBD" user create bob -Root "$ROOT" >/dev/null || { echo "crumbd user create failed" >&2; exit 1; }
BOB_TOKEN="$("$CRUMBD" user token bob -Root "$ROOT" | tail -n 1)"
"$CRUMBD" serve -Root "$ROOT" -Port 0 >"$SERVER_LOG" 2>&1 &
SERVER_PID=$!

for _ in $(seq 1 100); do
	grep -q "on port [0-9]* until" "$SERVER_LOG" 2>/dev/null && break
	sleep 0.1
done

PORT="$(grep -o 'on port [0-9]* until' "$SERVER_LOG" | head -n 1 | awk '{print $3}')"
[[ -n "$PORT" ]] || { echo "crumbd serve did not start:" >&2; cat "$SERVER_LOG" >&2; exit 1; }
SERVER="127.0.0.1:$PORT"
echo "crumbd serves $ROOT on $SERVER"
mkdir -p "$SCRATCH/Ws1" "$SCRATCH/Ws2"
[[ "$(as_user 1 login1 login -Server "$SERVER" -Token "$ADMIN_TOKEN")" == 0 ]] || { show login1; exit 1; }
[[ "$(as_user 2 login2 login -Server "$SERVER" -Token "$BOB_TOKEN")" == 0 ]] || { show login2; exit 1; }
[[ "$(as_user 1 ws1 workspace create alice-ws -Stream //Game/Main -Server "$SERVER" -LineEndings LF)" == 0 ]] || { show ws1; exit 1; }
[[ "$(as_user 2 ws2 workspace create bob-ws -Stream //Game/Main -Server "$SERVER" -LineEndings LF)" == 0 ]] || { show ws2; exit 1; }

WS1="$SCRATCH/Ws1"
WS2="$SCRATCH/Ws2"
python3 - "$WS1" <<'PYTHON'
import os, sys
root = sys.argv[1]
with open(os.path.join(root, "Shared.txt"), "w") as handle:
    for line in range(1, 21):
        handle.write(f"shared line {line}\n")
with open(os.path.join(root, "Notes.txt"), "w") as handle:
    handle.write("notes\n")
with open(os.path.join(root, "Art.bin"), "wb") as handle:
    handle.write(bytes(range(256)) * 64)
PYTHON
as_user 1 add add Shared.txt Notes.txt Art.bin >/dev/null
[[ "$(as_user 1 submit0 submit -Description "First files")" == 0 ]] || { show submit0; exit 1; }
[[ "$(as_user 2 sync0 sync)" == 0 ]] || { show sync0; exit 1; }

# 1. Both check out the text file; the second submit is refused, syncs, resolves and submits.
echo
echo "== 1. Two users change one text file"
C1="$(as_user 1 co1 checkout Shared.txt)"
C2="$(as_user 2 co2 checkout Shared.txt)"
sed -i.bak 's/^shared line 3$/alice changed line 3/' "$WS1/Shared.txt" && rm -f "$WS1/Shared.txt.bak"
sed -i.bak 's/^shared line 17$/bob changed line 17/' "$WS2/Shared.txt" && rm -f "$WS2/Shared.txt.bak"
S1="$(as_user 1 submit1 submit -Description "Alice's edit")"
S2="$(as_user 2 submit2 submit -Description "Bob's edit")"
echo "  bob's first submit (exit $S2):"
show submit2
SYNC="$(as_user 2 sync2 sync)"
echo "  bob's sync (exit $SYNC):"
show sync2
UNTOUCHED="no"
grep -q '^bob changed line 17$' "$WS2/Shared.txt" && ! grep -q '^alice changed line 3$' "$WS2/Shared.txt" && UNTOUCHED="yes"
RESOLVE="$(as_user 2 resolve2 resolve)"
echo "  bob's resolve (exit $RESOLVE):"
show resolve2
S3="$(as_user 2 submit3 submit -Description "Bob's edit")"
echo "  bob's second submit (exit $S3):"
show submit3
FRESH="$(as_user 1 sync1 sync)"
BOTH="no"
grep -q '^alice changed line 3$' "$WS1/Shared.txt" && grep -q '^bob changed line 17$' "$WS1/Shared.txt" && BOTH="yes"

if [[ "$C1$C2$S1" == "000" && "$S2" != 0 ]] && grep -q 'OutOfDate' "$SCRATCH/submit2.err" && grep -q 'Shared.txt' "$SCRATCH/submit2.err" &&
	[[ "$SYNC" == 0 ]] && grep -q '^needs-resolve Shared.txt' "$SCRATCH/sync2.out" && [[ "$UNTOUCHED" == yes && "$RESOLVE" == 0 ]] &&
	grep -q '^resolved Shared.txt merged' "$SCRATCH/resolve2.out" && [[ "$S3" == 0 && "$FRESH" == 0 && "$BOTH" == yes ]]; then
	report PASS "1. The second submit was refused as out of date naming Shared.txt, sync left the file and marked it needs-resolve, resolve merged it, it submitted, and a fresh sync has both edits"
else
	report FAIL "1. Two-user resolve (checkouts $C1/$C2, submits $S1/$S2/$S3, sync $SYNC, untouched $UNTOUCHED, resolve $RESOLVE, both edits $BOTH)"
fi

# 2. A second checkout of an exclusive file is refused with the holder's name.
echo
echo "== 2. A second checkout of an exclusive file"
as_user 2 sync2b sync >/dev/null
L1="$(as_user 1 lock1 checkout Art.bin)"
L2="$(as_user 2 lock2 checkout Art.bin)"
echo "  alice's checkout (exit $L1):"
show lock1
echo "  bob's checkout (exit $L2):"
show lock2

if [[ "$L1" == 0 ]] && grep -q 'admin' "$SCRATCH/lock2.out" "$SCRATCH/lock2.err" && grep -q 'alice-ws' "$SCRATCH/lock2.out" "$SCRATCH/lock2.err" &&
	grep -qi 'locked\|refused' "$SCRATCH/lock2.out" "$SCRATCH/lock2.err" && [[ ! -w "$WS2/Art.bin" ]]; then
	report PASS "2. The second checkout of Art.bin was refused, naming the holder admin@alice-ws, and the file stayed read-only"
else
	report FAIL "2. Exclusive checkout (alice $L1, bob $L2)"
fi

as_user 1 revertart revert Art.bin >/dev/null

# 3. A file edited without checkout is hijacked, picked up by reconcile and submitted.
echo
echo "== 3. A file edited without checkout"
chmod u+w "$WS2/Notes.txt"
echo "edited offline" >>"$WS2/Notes.txt"
ST="$(as_user 2 status2 status)"
echo "  status (exit $ST):"
show status2
RC="$(as_user 2 reconcile2 reconcile)"
echo "  reconcile (exit $RC):"
show reconcile2
ST2="$(as_user 2 status3 status)"
S4="$(as_user 2 submit4 submit -Description "Offline notes")"
echo "  submit (exit $S4):"
show submit4
as_user 1 sync1b sync >/dev/null

if [[ "$ST" == 0 ]] && grep -q '^hijacked Notes.txt' "$SCRATCH/status2.out" && [[ "$RC" == 0 ]] && grep -q 'Notes.txt' "$SCRATCH/reconcile2.out" &&
	grep -q '^opened Notes.txt' "$SCRATCH/status3.out" && [[ "$S4" == 0 ]] && grep -q '^edited offline$' "$WS1/Notes.txt" && [[ ! -w "$WS2/Notes.txt" ]]; then
	report PASS "3. status reported Notes.txt hijacked, reconcile opened it, and it was submitted and synced to the other workspace"
else
	report FAIL "3. Hijacked file (status $ST, reconcile $RC, submit $S4)"
fi

echo
echo "== Summary"
for line in "${RESULTS[@]}"; do
	echo "$line"
done

if [[ $FAILURES -eq 0 ]]; then
	echo "PASS  Step 4 exit test"
	exit 0
fi

echo "FAIL  Step 4 exit test: $FAILURES criteria failed"
exit 1
