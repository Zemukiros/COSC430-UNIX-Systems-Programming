#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p results
{
  echo 'COSC 430 - Phase 2 environment'
  echo "Captured at: $(date -Is)"
  echo "Working folder: $PWD"
  echo '--- Ubuntu version ---'
  (lsb_release -a 2>&1 || cat /etc/os-release)
  echo '--- Linux kernel ---'
  uname -a
  echo '--- Compiler ---'
  gcc --version | head -n 1
  echo '--- CPU ---'
  lscpu | grep -E '^(Architecture|CPU\(s\)|Model name|Hypervisor vendor):' || true
  echo '--- Memory ---'
  free -h
  echo '--- File system used for benchmarks ---'
  stat -f -c '%T %n' .
  echo '--- Virtualization (when detectable) ---'
  (systemd-detect-virt || true)
} | tee results/environment.txt
