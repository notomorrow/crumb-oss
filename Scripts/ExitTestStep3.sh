#!/usr/bin/env bash
# The exit test of build step 3, Depot and first submit, run against the real crumbd and crumb binaries.
#
#   Scripts/ExitTestStep3.sh <folder-to-import> [crumb] [crumbd]
#
# 1. Two workspaces on one machine: the first adds a copy of <folder-to-import> and submits, the second syncs and
#    must match it byte for byte (Text files compared in their LF form, since both workspaces use LF).
# 2. crumb submit is killed during the upload of a large generated file, and submitting again finishes without
#    sending the chunks the server already stored.
# 3. crumbd is killed with SIGKILL during the commit of many files and restarted: the change is either wholly present
#    or wholly absent, and submitting again finishes.
#
# The binaries default to the build folder's Development output. Scratch files go under build/agent-client/ only and
# are removed at the end (set KEEP=1 to keep them). Nothing is written inside the imported folder.
set -u

REPO="$(cd "$(dirname "$0")/.." && pwd)"
IMPORT="${1:-}"

if [[ -z "$IMPORT" || ! -d "$IMPORT" ]]; then
	echo "Usage: $0 <folder-to-import> [crumb] [crumbd]" >&2
	exit 2
fi

IMPORT="$(cd "$IMPORT" && pwd)"

find_binary() {
	local name="$1"
	for folder in "$REPO/build/agent-client/Development" "$REPO/build/macos/Development" "$REPO/build/linux/Development"; do
		if [[ -x "$folder/$name" ]]; then
			echo "$folder/$name"
			return
		fi
	done
}

CRUMB="${2:-$(find_binary crumb)}"
CRUMBD="${3:-$(find_binary crumbd)}"

if [[ ! -x "$CRUMB" || ! -x "$CRUMBD" ]]; then
	echo "crumb or crumbd was not found; pass their paths as the second and third arguments" >&2
	exit 2
fi

CRUMB="$(cd "$(dirname "$CRUMB")" && pwd)/$(basename "$CRUMB")"
CRUMBD="$(cd "$(dirname "$CRUMBD")" && pwd)/$(basename "$CRUMBD")"
SCRATCH="$REPO/build/agent-client/ExitTestStep3"

case "$SCRATCH/" in
	"$IMPORT"/*) echo "The scratch folder $SCRATCH is inside the imported folder, which must not be written" >&2; exit 2 ;;
esac

rm -rf "$SCRATCH"
mkdir -p "$SCRATCH"
export CRUMB_CONFIG_FOLDER="$SCRATCH/Config"
ROOT="$SCRATCH/ServerRoot"
SERVER_LOG=""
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

now() {
	python3 -c 'import time; print(time.time())'
}

elapsed() {
	python3 -c "print(f'{$2 - $1:.2f}')"
}

START_COUNT=0

start_server() {
	local port="$1"
	START_COUNT=$((START_COUNT + 1))
	SERVER_LOG="$SCRATCH/crumbd.$START_COUNT.log"
	"$CRUMBD" serve -Root "$ROOT" -Port "$port" >"$SERVER_LOG" 2>&1 &
	SERVER_PID=$!

	for _ in $(seq 1 100); do
		if grep -q "on port [0-9]* until" "$SERVER_LOG" 2>/dev/null; then
			return 0
		fi

		if ! kill -0 "$SERVER_PID" 2>/dev/null; then
			return 1
		fi

		sleep 0.1
	done

	return 1
}

# Server root, depot, server, login and two workspaces.
TOKEN="$("$CRUMBD" init -Root "$ROOT" | tail -n 1)"
"$CRUMBD" depot create Game -Root "$ROOT" >/dev/null || { echo "crumbd depot create failed" >&2; exit 1; }
start_server 0 || { echo "crumbd serve did not start:" >&2; cat "$SERVER_LOG" >&2; exit 1; }
PORT="$(grep -o 'on port [0-9]* until' "$SERVER_LOG" | head -n 1 | awk '{print $3}')"
SERVER="127.0.0.1:$PORT"
echo "crumbd serves $ROOT on $SERVER"
"$CRUMB" login -Server "$SERVER" -Token "$TOKEN" >/dev/null || { echo "crumb login failed" >&2; exit 1; }

WS1="$SCRATCH/First"
WS2="$SCRATCH/Second"
mkdir -p "$WS1" "$WS2"
(cd "$WS1" && "$CRUMB" workspace create first -Stream //Game/Main -Server "$SERVER" -LineEndings LF >/dev/null) || exit 1
(cd "$WS2" && "$CRUMB" workspace create second -Stream //Game/Main -Server "$SERVER" -LineEndings LF >/dev/null) || exit 1

# 1. Import, add, submit, sync and compare.
echo
echo "== 1. Import $IMPORT, submit it from one workspace and sync it into another"
rsync -a --exclude '.crumb' "$IMPORT"/ "$WS1"/
FILE_COUNT="$(cd "$WS1" && find . -type f ! -path './.crumb/*' | wc -l | tr -d ' ')"
IMPORT_BYTES="$(du -sk "$WS1" | awk '{print $1}')"
echo "Copied $FILE_COUNT files, $((IMPORT_BYTES / 1024)) MiB"

T0="$(now)"
(cd "$WS1" && "$CRUMB" add . >"$SCRATCH/add.out" 2>&1)
ADD_STATUS=$?
T1="$(now)"
ADDED="$(grep -c '^add ' "$SCRATCH/add.out")"
SKIPPED="$(grep -c '^skipped ' "$SCRATCH/add.out")"
echo "add: $ADDED opened, $SKIPPED skipped in $(elapsed "$T0" "$T1") s"
grep '^skipped ' "$SCRATCH/add.out" | head -n 10

T0="$(now)"
(cd "$WS1" && "$CRUMB" submit -Description "Import of $(basename "$IMPORT")" >"$SCRATCH/submit1.out" 2>"$SCRATCH/submit1.err")
SUBMIT_STATUS=$?
T1="$(now)"
SUBMIT_SECONDS="$(elapsed "$T0" "$T1")"
tail -n 1 "$SCRATCH/submit1.out"
echo "submit took $SUBMIT_SECONDS s"

T0="$(now)"
(cd "$WS2" && "$CRUMB" sync >"$SCRATCH/sync1.out" 2>&1)
SYNC_STATUS=$?
T1="$(now)"
SYNC_SECONDS="$(elapsed "$T0" "$T1")"
tail -n 1 "$SCRATCH/sync1.out"
echo "sync took $SYNC_SECONDS s"

(cd "$WS1" && "$CRUMB" describe 1 -Json >"$SCRATCH/describe1.json" 2>&1)
COMPARE="$(python3 - "$WS1" "$WS2" "$SCRATCH/describe1.json" "$SCRATCH/add.out" <<'PYTHON'
import json, os, sys
first, second, describe, add_out = sys.argv[1:5]
types = {}
for line in open(describe, encoding="utf-8"):
    line = line.strip()
    if not line:
        continue
    row = json.loads(line)
    if row["state"] in ("change", "description"):
        continue
    types[row["path"]] = row["detail"].split(" ")[0]
skipped = set()
for line in open(add_out, encoding="utf-8"):
    if line.startswith("skipped "):
        skipped.add(line[len("skipped "):].split(" ")[0])
def walk(root):
    found = {}
    for folder, folders, files in os.walk(root):
        folders[:] = [f for f in folders if not (folder == root and f == ".crumb")]
        for name in files:
            full = os.path.join(folder, name)
            found[os.path.relpath(full, root).replace(os.sep, "/")] = full
    return found
left, right = walk(first), walk(second)
same = normalized = differ = 0
problems = []
for path, full in sorted(left.items()):
    if path not in types:
        continue
    if path not in right:
        problems.append(f"missing in the second workspace: {path}")
        continue
    a, b = open(full, "rb").read(), open(right[path], "rb").read()
    if a == b:
        same += 1
    elif types[path].startswith("Text") and a.replace(b"\r\n", b"\n") == b:
        normalized += 1
    else:
        differ += 1
        problems.append(f"differs: {path}")
    if os.access(right[path], os.W_OK):
        problems.append(f"writable after sync: {path}")
extra = [p for p in right if p not in types]
for path in extra:
    problems.append(f"extra in the second workspace: {path}")
print(f"{len(types)} {same} {normalized} {differ} {len(problems)}")
for problem in problems[:20]:
    print(problem)
PYTHON
)"
read -r SUBMITTED_FILES SAME NORMALIZED DIFFER PROBLEMS <<<"$(echo "$COMPARE" | head -n 1)"
echo "$COMPARE" | tail -n +2
echo "compared $SUBMITTED_FILES submitted files: $SAME identical, $NORMALIZED identical in their LF form, $DIFFER different"
SYNCED_BYTES="$(du -sk "$WS2" | awk '{print $1}')"
echo "throughput: submit $(python3 -c "print(f'{$IMPORT_BYTES / 1024 / max($SUBMIT_SECONDS, 0.01):.0f}')") MiB/s, sync $(python3 -c "print(f'{$SYNCED_BYTES / 1024 / max($SYNC_SECONDS, 0.01):.0f}')") MiB/s, $(python3 -c "print(f'{$SUBMITTED_FILES / max($SYNC_SECONDS, 0.01):.0f}')") files/s synced"

if [[ $ADD_STATUS -eq 0 && $SUBMIT_STATUS -eq 0 && $SYNC_STATUS -eq 0 && "$SUBMITTED_FILES" == "$ADDED" && "$PROBLEMS" == "0" && "$SUBMITTED_FILES" -gt 0 ]]; then
	report PASS "1. The second workspace matches the first byte for byte ($SUBMITTED_FILES files, $NORMALIZED compared in LF form, $SKIPPED skipped by add as names the depot refuses)"
else
	report FAIL "1. The second workspace does not match the first (add $ADD_STATUS, submit $SUBMIT_STATUS, sync $SYNC_STATUS, $PROBLEMS problems)"
fi

(cd "$WS2" && "$CRUMB" sync >"$SCRATCH/sync1b.out" 2>&1)
if grep -q '^synced @1 0 file(s) changed' "$SCRATCH/sync1b.out"; then
	report PASS "1b. A second sync changes nothing"
else
	report FAIL "1b. A second sync changed files: $(tail -n 1 "$SCRATCH/sync1b.out")"
fi

# 2. Kill crumb submit during an upload, then submit again.
echo
echo "== 2. Kill crumb submit during the upload of a large file and submit again"
BIG_MIB=768
mkdir -p "$WS1/Generated"
head -c $((BIG_MIB * 1024 * 1024)) /dev/urandom >"$WS1/Generated/Large.bin"
(cd "$WS1" && "$CRUMB" add Generated/Large.bin >/dev/null)
CHUNKS_BEFORE="$(du -sk "$ROOT/Chunks" | awk '{print $1}')"
(cd "$WS1" && exec "$CRUMB" submit -Description "A large generated file" >"$SCRATCH/submit2a.out" 2>"$SCRATCH/submit2a.err") &
SUBMIT_PID=$!
KILLED_AT=""

for _ in $(seq 1 600); do
	if grep -q '^begun:' "$SCRATCH/submit2a.err" 2>/dev/null; then
		NOW_KIB="$(du -sk "$ROOT/Chunks" | awk '{print $1}')"

		if (((NOW_KIB - CHUNKS_BEFORE) > BIG_MIB * 1024 / 4)); then
			kill -9 "$SUBMIT_PID" 2>/dev/null
			KILLED_AT="$(((NOW_KIB - CHUNKS_BEFORE) / 1024)) MiB stored"
			break
		fi
	fi

	if ! kill -0 "$SUBMIT_PID" 2>/dev/null; then
		break
	fi

	sleep 0.05
done

wait "$SUBMIT_PID" 2>/dev/null
FIRST_MISSING="$(grep -o '^begun: [0-9]*' "$SCRATCH/submit2a.err" | awk '{print $2}')"
echo "first run: $(cat "$SCRATCH/submit2a.err" | tr '\n' ' ')"
echo "killed after ${KILLED_AT:-the run ended by itself}"

(cd "$WS1" && "$CRUMB" submit -Description "A large generated file" >"$SCRATCH/submit2b.out" 2>"$SCRATCH/submit2b.err")
RERUN_STATUS=$?
echo "second run: $(cat "$SCRATCH/submit2b.err" | tr '\n' ' ')"
tail -n 1 "$SCRATCH/submit2b.out"
SECOND_MISSING="$(grep -o '^begun: [0-9]*' "$SCRATCH/submit2b.err" | awk '{print $2}')"
SECOND_SENT="$(grep -o 'missing on the server, [0-9]* sent' "$SCRATCH/submit2b.out" | awk '{print $5}')"

(cd "$WS2" && "$CRUMB" sync >/dev/null 2>&1)
if [[ -n "$KILLED_AT" && $RERUN_STATUS -eq 0 && -n "$FIRST_MISSING" && -n "$SECOND_MISSING" && "$SECOND_MISSING" -lt "$FIRST_MISSING" && "$SECOND_SENT" == "$SECOND_MISSING" ]] &&
	grep -q 'resuming an earlier submit' "$SCRATCH/submit2b.out" && cmp -s "$WS1/Generated/Large.bin" "$WS2/Generated/Large.bin"; then
	report PASS "2. After killing the client with $KILLED_AT, the rerun resumed its key and sent $SECOND_SENT of the $FIRST_MISSING chunks first missing; the file synced intact"
else
	report FAIL "2. Resuming a killed submit (killed: ${KILLED_AT:-no}, rerun $RERUN_STATUS, first missing ${FIRST_MISSING:-?}, then missing ${SECOND_MISSING:-?}, sent ${SECOND_SENT:-?})"
fi

# 3. Kill crumbd during the commit of many files, restart it and submit again.
echo
echo "== 3. Kill crumbd with SIGKILL during the commit of many files and restart it"
MANY=20000
python3 - "$WS1/Many" "$MANY" <<'PYTHON'
import os, sys
root, count = sys.argv[1], int(sys.argv[2])
for index in range(count):
    folder = os.path.join(root, f"Folder{index % 100}")
    os.makedirs(folder, exist_ok=True)
    with open(os.path.join(folder, f"File{index}.txt"), "w") as handle:
        handle.write(f"file {index} of the commit test\n")
PYTHON
(cd "$WS1" && "$CRUMB" add Many >/dev/null)
CHANGES_BEFORE="$(cd "$WS1" && "$CRUMB" log | grep -c '^change ')"
(cd "$WS1" && exec "$CRUMB" submit -Description "Many files" >"$SCRATCH/submit3a.out" 2>"$SCRATCH/submit3a.err") &
SUBMIT_PID=$!
SERVER_KILLED=""

# The depot's write-ahead log grows while the commit's transaction writes, so crumbd is killed the moment it does, or
# after KILL_DELAY seconds when it doesn't.
wal_bytes() {
	local total=0
	for wal in "$ROOT"/Meta/*-wal; do
		[[ -f "$wal" ]] || continue
		total=$((total + $(stat -f %z "$wal" 2>/dev/null || stat -c %s "$wal")))
	done
	echo "$total"
}

WAL_AT_UPLOAD=""
UPLOADED_AT=""

for _ in $(seq 1 20000); do
	if [[ -z "$WAL_AT_UPLOAD" ]] && grep -q '^uploaded:' "$SCRATCH/submit3a.err" 2>/dev/null; then
		WAL_AT_UPLOAD="$(wal_bytes)"
		UPLOADED_AT="$(now)"
	fi

	if [[ -n "$WAL_AT_UPLOAD" ]]; then
		if [[ "$(wal_bytes)" -gt "$WAL_AT_UPLOAD" ]]; then
			kill -9 "$SERVER_PID" 2>/dev/null
			SERVER_KILLED="while the commit's transaction was writing the depot's log"
			break
		fi

		if python3 -c "import sys, time; sys.exit(0 if time.time() - $UPLOADED_AT > ${KILL_DELAY:-3} else 1)"; then
			kill -9 "$SERVER_PID" 2>/dev/null
			SERVER_KILLED="${KILL_DELAY:-3} s after the upload, the log not having grown"
			break
		fi
	fi

	if ! kill -0 "$SUBMIT_PID" 2>/dev/null; then
		break
	fi

	sleep 0.002
done

wait "$SERVER_PID" 2>/dev/null
wait "$SUBMIT_PID" 2>/dev/null
FIRST_STATUS=$?
echo "first run: exit $FIRST_STATUS, $(tail -n 1 "$SCRATCH/submit3a.err")"
echo "crumbd killed: ${SERVER_KILLED:-no, the submit ended first}"

SERVER_PID=""
start_server "$PORT" || { report FAIL "3. crumbd did not restart on port $PORT"; }
LOG_AFTER="$(cd "$WS1" && "$CRUMB" log 2>&1)" || WHOLE_CHECK_FAILED="crumb log failed after the restart: $LOG_AFTER"
CHANGES_AFTER="$(echo "$LOG_AFTER" | grep -c '^change ')"
LATEST="$(cd "$WS1" && "$CRUMB" log -Max 1 | awk '{print $2}')"
STATE="absent"
WHOLE="yes"

if [[ "$CHANGES_AFTER" -gt "$CHANGES_BEFORE" ]]; then
	STATE="present"
	DESCRIBED="$(cd "$WS1" && "$CRUMB" describe "$LATEST" | grep -c '^add Many/')"
	[[ "$DESCRIBED" == "$MANY" ]] || WHOLE="no ($DESCRIBED of $MANY files)"
fi

echo "after the restart the change is $STATE"
OPENED_BEFORE_RERUN="$(cd "$WS1" && "$CRUMB" status | grep -c '^opened ')"

if [[ "$OPENED_BEFORE_RERUN" -gt 0 ]]; then
	(cd "$WS1" && "$CRUMB" submit -Description "Many files" >"$SCRATCH/submit3b.out" 2>"$SCRATCH/submit3b.err")
	RERUN_STATUS=$?
	tail -n 1 "$SCRATCH/submit3b.out"
	cat "$SCRATCH/submit3b.err" | tail -n 1
else
	echo "the first run had finished before crumbd died, so there is nothing to submit again"
	RERUN_STATUS=$FIRST_STATUS
fi
FINAL="$(cd "$WS1" && "$CRUMB" log -Max 1 | awk '{print $2}')"
FINAL_FILES="$(cd "$WS1" && "$CRUMB" describe "$FINAL" | grep -c '^add Many/')"
OPENED_LEFT="$(cd "$WS1" && "$CRUMB" status | grep -c '^opened ')"
(cd "$WS2" && "$CRUMB" sync >/dev/null 2>&1)
SYNCED_MANY="$(find "$WS2/Many" -type f 2>/dev/null | wc -l | tr -d ' ')"

if [[ -n "${WHOLE_CHECK_FAILED:-}" ]]; then
	WHOLE="unknown: $WHOLE_CHECK_FAILED"
fi

if [[ -n "$SERVER_KILLED" && "$WHOLE" == "yes" && $RERUN_STATUS -eq 0 && "$FINAL_FILES" == "$MANY" && "$OPENED_LEFT" == "0" && "$SYNCED_MANY" == "$MANY" ]]; then
	report PASS "3. crumbd killed during the commit left the change wholly $STATE; the rerun finished with all $MANY files in change $FINAL"
else
	report FAIL "3. Killing crumbd during the commit (killed: ${SERVER_KILLED:-no}, change $STATE, whole: $WHOLE, rerun $RERUN_STATUS, $FINAL_FILES files in change $FINAL, $OPENED_LEFT left opened, $SYNCED_MANY synced)"
fi

echo
echo "== Summary"
for line in "${RESULTS[@]}"; do
	echo "$line"
done

if [[ $FAILURES -eq 0 ]]; then
	echo "PASS  Step 3 exit test"
	exit 0
fi

echo "FAIL  Step 3 exit test: $FAILURES criteria failed"
exit 1
