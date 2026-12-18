#!/bin/sh
set -eu
export LC_ALL=C
dir=$1
min=$2
set --
for source in client/*.c common/*.c server/*.c server/db/*.c; do
    base="$dir/${source%.c}"
    if [ ! -f "$base.gcno" ] || [ ! -f "$base.gcda" ]; then
        echo "FAIL: missing coverage data for $source" >&2
        exit 1
    fi
    set -- "$@" "$base.gcno"
done

report=$(gcov -n "$@")
printf '%s\n' "$report" | awk -v min="$min" -v expected="$#" '
    /^File / { file = $2; gsub(/\047/, "", file) }
    /^Lines executed:/ {
        if (file ~ /\.c$/) {
            split($0, a, /[:% ]+/)
            lines = a[5]
            covered = int(a[3] * lines / 100 + 0.5)
            printf "  %-26s %6.2f%%  (%d/%d)\n", file, a[3], covered, lines
            hit += covered
            total += lines
            files++
        }
        file = ""
    }
    END {
        if (files != expected || !total) {
            print "FAIL: incomplete gcov report"
            exit 1
        }
        printf "  %-26s %6.2f%%  (%d/%d)\n", "TOTAL", 100 * hit / total, hit, total
        if (100 * hit <= min * total) {
            printf "FAIL: coverage must exceed %d%%\n", min
            exit 1
        }
    }'
