#!/usr/bin/env bash
# Run one CI command and surface its tail as a GitHub Actions error annotation.
# Usage: bash ci/ci_step.sh <label> <command> [args...]
if [ $# -lt 2 ]; then
    printf 'usage: ci_step.sh <label> <command> [args...]\n' >&2
    exit 2
fi

label="$1"
shift
logfile="$(printf '%s' "$label" | tr -c 'A-Za-z0-9' '-').log"

"$@" 2>&1 | tee "$logfile"
statuses=("${PIPESTATUS[@]}")
status=${statuses[0]}
tee_status=${statuses[1]}

if [ "$tee_status" -ne 0 ]; then
    printf '::error::%s log capture failed (exit %s)\n' "$label" "$tee_status"
    exit "$tee_status"
fi

if [ "$status" -ne 0 ]; then
    detail="$(grep -n -E 'error:|FAILED:|undefined reference|collect2:' "$logfile" \
        | head -n 20 | tr -d '\r' | tr '\n' ' ' | sed 's/%/%25/g' | cut -c1-2500)"
    if [ -z "$detail" ]; then
        detail="$(tail -n 20 "$logfile" | tr -d '\r' | tr '\n' ' ' | sed 's/%/%25/g' | cut -c1-1500)"
    fi
    printf '::error::%s failed (exit %s): %s\n' "$label" "$status" "$detail"
    exit "$status"
fi
