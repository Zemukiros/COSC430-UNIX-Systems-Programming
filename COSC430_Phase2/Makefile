CC = gcc
CFLAGS = -std=c11 -O2 -Wall -Wextra -Wpedantic

.PHONY: all demo research graphs clean check
all: benchmark_io benchmark_process

benchmark_io: src/benchmark_io.c
	$(CC) $(CFLAGS) -o $@ $<

benchmark_process: src/benchmark_process.c
	$(CC) $(CFLAGS) -o $@ $<

# Fast classroom demonstration: 3 trials per configuration.
demo: all
	bash scripts/run_all.sh --quick

# Full study: 7 trials per configuration.
research: all
	bash scripts/run_all.sh

graphs:
	python3 scripts/analyze.py results/io_raw.csv results/process_raw.csv results

check: all
	bash scripts/smoke_test.sh

clean:
	rm -f benchmark_io benchmark_process
