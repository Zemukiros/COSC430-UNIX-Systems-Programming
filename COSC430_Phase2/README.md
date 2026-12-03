# COSC 430 — Phase 2: Systems Performance Research

This project measures the performance of common UNIX file-transfer and process-creation methods using C programs. I ran the benchmarks in **Ubuntu 26.04 LTS on WSL2**, collected repeated measurements, and used Python to calculate statistics and produce the graphs.

## What is included

- `src/benchmark_io.c` — compares `read/write`, `fread/fwrite`, `mmap`, and `sendfile` when copying 1, 8, and 32 MiB files. It also verifies the copied data.
- `src/benchmark_process.c` — compares `fork()+exec()`, `vfork()+exec()`, and `posix_spawn()` with parent memory allocations of 0, 64, and 256 MiB.
- `Makefile` — builds the two C programs and runs tests or benchmarks.
- `scripts/smoke_test.sh` — checks that the programs run and produce the expected CSV results.
- `scripts/run_all.sh` — runs the experiments and analysis.
- `scripts/analyze.py` — computes descriptive statistics and creates the graphs.
- `scripts/environment.sh` — records the system configuration.
- `results/` — the actual Ubuntu WSL2 raw data, summary tables, environment record, and graphs.

## Build and test

From this project directory in Ubuntu:

```bash
sudo apt install -y build-essential make python3 python3-matplotlib
make
make check
```

To rerun the full experiment (this **replaces** the saved CSV results and graphs in `results/`):

```bash
bash scripts/environment.sh
make research
```

To regenerate statistics and figures from the included raw data without rerunning the benchmarks:

```bash
make graphs
```

## Experimental setup and results

The full run used **7 trials per method and configuration**: 84 file-I/O trials (4 methods × 3 file sizes × 7 trials) and 63 process-creation trials (3 methods × 3 memory allocations × 7 trials). The analysis reports mean, median, standard deviation, minimum, and maximum. The graphs plot median file throughput (MiB/s) and median process-creation latency (microseconds per launch).

The file transfers were measured with cached I/O and **without `fsync()`**, so the figures are not measurements of durable disk-write speed. Measurements can change with system load, caching, and environment settings.

For the tested 32 MiB transfers, `sendfile` had the highest median throughput. For a 256 MiB parent allocation, `fork()+exec()` had substantially higher median latency than the other process-creation approaches. Refer to the data and graphs in `results/` for the exact numbers.
