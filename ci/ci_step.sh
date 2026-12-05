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
    test_detail="$(grep -A 12 -E 'The following tests FAILED|Errors while running CTest|AddressSanitizer|runtime error:' "$logfile" \
        | head -n 40 | tr -d '\r' | tr '\n' ' ' | sed 's/%/%25/g' | cut -c1-1200)"
    if [ -n "$test_detail" ]; then
        detail="$detail $test_detail"
    fi
    assert_detail="$(grep -n -E 'EXPECT_(TRUE|EQ|NE|LE|GE) failed' "$logfile" \
        | head -n 20 | tr -d '\r' | tr '\n' ' ' | sed 's/%/%25/g' | cut -c1-1500)"
    if [ -n "$assert_detail" ]; then
        detail="$detail $assert_detail"
    fi
    if [ -z "$detail" ]; then
        detail="$(tail -n 20 "$logfile" | tr -d '\r' | tr '\n' ' ' | sed 's/%/%25/g' | cut -c1-1500)"
    fi
    printf '::error::%s failed (exit %s): %s\n' "$label" "$status" "$detail"
    exit "$status"
fi

# Surface CTest skips so a GPU-less runner cannot silently look fully green.
if [ "$status" -eq 0 ] && { [ "$label" = "Test" ] || [ "$label" = "Repeat" ]; }; then
    skipped="$(grep -E 'Test +#[0-9]+:.*\*\*\*Skipped' "$logfile" \
        | sed -E 's/.*Test +#[0-9]+: *([^ ]+).*/\1/' \
        | sort -u | tr '\n' ' ' | sed 's/%/%25/g' | cut -c1-500)"
    if [ -n "$skipped" ]; then
        printf '::notice::%s skipped target(s): %s\n' "$label" "$skipped"
    fi
fi

exit "$status"
