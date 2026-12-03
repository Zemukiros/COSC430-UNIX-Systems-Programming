# COSC 430 - Phase 1: Enhanced UNIX Shell

**Course:** COSC 430 Systems Programming II  
**Assignment:** Phase 1 - Enhanced UNIX Shell  
**Date:** November 7, 2026

## Overview

For this project, I expanded the Chapter 5 `smallsh.c` example into a working UNIX shell. My shell runs commands, manages foreground and background processes, handles Ctrl+C and Ctrl+Z, and supports the `jobs`, `bg`, `fg`, and `kill` commands.

I completed the programming, debugging, and testing on Ubuntu running through WSL2. The shell is written in C. I used GCC and Make to build it, and Python's `pexpect` library to run the automated tests.

## Files

- `smallsh.c` - C source code for the shell
- `Makefile` - commands for compiling and testing
- `tests/` - automated tests
- `docs/` - project notes and test checklist

## How I Ran the Program

I opened the Ubuntu terminal and ran:

```bash
cd ~/COSC430_Phase1_smallsh
make
./smallsh
```

After the `smallsh$` prompt appeared, I tested commands such as:

```text
smallsh$ echo Hello from my UNIX shell
smallsh$ sleep 60 &
smallsh$ jobs
smallsh$ kill %2
```

The number after `%` is the job number displayed by the shell. It may be different each time.

I also tested stopping a foreground command with Ctrl+Z, resuming it with `bg`, and bringing it back with `fg`. Pressing Ctrl+C stopped the foreground command without closing the shell.

To leave the shell, I typed:

```text
smallsh$ exit
```

## Testing

I ran the automated tests from the project folder using:

```bash
make test
```

**Result:** All 10 automated tests passed in Ubuntu WSL2. I also manually checked command execution, background jobs, job tracking, `kill`, Ctrl+C, Ctrl+Z, `bg`, and `fg`. Screenshots and brief explanations of these tests are included in my Phase 1 report.

## Notes

The main goal of this phase was process management and job control. My shell supports those required features, but it is not intended to replace a full shell such as Bash. Features such as pipes and input/output redirection were not part of my Phase 1 implementation.
