#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p results/check
./benchmark_io --quick > results/check/io_raw.csv
./benchmark_process --quick > results/check/process_raw.csv
python3 scripts/analyze.py results/check/io_raw.csv results/check/process_raw.csv results/check
python3 - <<'PY'
import csv
with open('results/check/io_raw.csv') as f: data=list(csv.DictReader(f))
assert len(data)==36, f'Expected 36 I/O trials; got {len(data)}'
assert {(r['method'],r['size_mib']) for r in data} == {(m,s) for m in ('read_write','fread_fwrite','mmap','sendfile') for s in ('1','8','32')}
with open('results/check/process_raw.csv') as f: rows=list(csv.DictReader(f))
assert len(rows)==27, f'Expected 27 process trials; got {len(rows)}'
assert {(r['method'],r['parent_memory_mib']) for r in rows} == {(m,s) for m in ('fork_exec','vfork_exec','posix_spawn') for s in ('0','64','256')}
print('PASS: CSV rows, methods, file sizes, and memory sizes')
PY
