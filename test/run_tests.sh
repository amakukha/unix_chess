#!/bin/bash
# Replays the games from *.in and compares everything the program prints with
# *.out, which was printed by the original program. See README.md. The exception
# is uci_*.out: the original has no UCI, so these were printed by the port.

root="$(cd "$(dirname "$0")/.." && pwd)"
export CHESS_BOOK="$root/orig/book"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cd "$tmp" || exit 1

failed=0
total=0
for input in "$root"/test/*.in; do
    name="$(basename "$input" .in)"
    case "$name" in
        pio_*)  program="$root/chess-pio" ;;
        uci_*)  program="$root/chess-uci" ;;
        *)      program="$root/chess" ;;
    esac
    total=$((total+1))
    "$program" < "$input" > out 2>&1
    if ! cmp -s out "$root/test/$name.out"; then
        echo "FAILED: $name"
        diff out "$root/test/$name.out" | head -5
        failed=$((failed+1))
    fi
done
echo "$((total-failed)) of $total tests passed"
[ "$failed" -eq 0 ]
