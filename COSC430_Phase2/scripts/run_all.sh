#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mode="${1:-}"
if [[ -n "$mode" && "$mode" != "--quick" ]]; then
  echo 'Usage: bash scripts/run_all.sh [--quick]' >&2; exit 2
fi
output="results"
if [[ "$mode" == "--quick" ]]; then output="results/demo"; fi
mkdir -p "$output"
printf '\n=== Phase 2: file I/O benchmark ===\n'
./benchmark_io ${mode:+"$mode"} > "$output/io_raw.csv"
printf '\n=== Phase 2: process creation benchmark ===\n'
./benchmark_process ${mode:+"$mode"} > "$output/process_raw.csv"
printf '\n=== Statistics and figures ===\n'
python3 scripts/analyze.py "$output/io_raw.csv" "$output/process_raw.csv" "$output"
printf '\nSaved raw CSV, summaries, and graphs in: %s/%s/\n' "$PWD" "$output"
