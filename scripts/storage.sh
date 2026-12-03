#!/usr/bin/env bash
# How much of the disk Project Typhoon uses, by part. With --log "note", adds a row to docs/logs/storage.csv.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; T="$(dirname "$ROOT")"; B="$ROOT/upstream/pc-thelaststory/build"
mb() { du -smc "$@" 2>/dev/null | tail -1 | cut -f1; }
total=$(mb "$T"); disc=$(mb "$B/extract"); tools=$(mb "$T/android-tools"); sess=$(mb "$ROOT/sessions")
other=$((total - disc - tools - sess)); free=$(df -BM --output=avail "$T" | tail -1 | tr -dc 0-9)
printf '%-34s %6s MB\n' "Game files from your disc" "$disc" "Android build tools" "$tools" \
    "Recorded play sessions" "$sess" "Builds, code and everything else" "$other" "Total in $T" "$total" "Free on the disk" "$free"
if [ "${1:-}" = --log ]; then
    L="$ROOT/docs/logs/storage.csv"
    [ -f "$L" ] || echo "date,total_mb,game_files_mb,android_tools_mb,sessions_mb,builds_and_other_mb,disk_free_mb,note" > "$L"
    echo "$(date +%F),$total,$disc,$tools,$sess,$other,$free,${2:-}" >> "$L"
fi
