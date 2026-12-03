#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <spawn.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

/* COSC 430, Phase 2: measure creating + execing + waiting for /usr/bin/true.
 * The parent first commits its allocated memory, then all three methods
 * operate with the same command and synchronized waitpid per process.
 */
extern char **environ;
#define MIB (1024UL * 1024UL)
static const char *program = "/usr/bin/true";
static char *const program_argv[] = {"true", NULL};
static void fail(const char *msg) { perror(msg); exit(EXIT_FAILURE); }
static double now_ms(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) fail("clock_gettime");
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1000000.0;
}
static void launch_once(int mode) {
    pid_t pid;
    if (mode == 0) {
        pid = fork();
        if (pid < 0) fail("fork");
        if (pid == 0) {
            execve(program, program_argv, environ);
            _exit(127);
        }
    } else if (mode == 1) {
        pid = vfork();
        if (pid < 0) fail("vfork");
        if (pid == 0) {
            /* vfork child must not touch parent's memory or return to caller. */
            execve(program, program_argv, environ);
            _exit(127);
        }
    } else {
        int rc = posix_spawn(&pid, program, NULL, NULL, program_argv, environ);
        if (rc != 0) { errno = rc; fail("posix_spawn"); }
    }
    int status;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno == EINTR) continue;
        fail("waitpid");
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "Child failed, method=%d, status=%d\n", mode, status);
        exit(EXIT_FAILURE);
    }
}
int main(int argc, char **argv) {
    bool quick = (argc == 2 && strcmp(argv[1], "--quick") == 0);
    if (argc > 2 || (argc == 2 && !quick)) {
        fprintf(stderr, "Usage: %s [--quick]\n", argv[0]); return 2;
    }
    if (access(program, X_OK) != 0) fail("/usr/bin/true not found");
    const int trials = quick ? 3 : 7;
    const int iterations = quick ? 15 : 50;
    const int mem_sizes[] = {0, 64, 256};
    const char *names[] = {"fork_exec", "vfork_exec", "posix_spawn"};
    printf("method,parent_memory_mib,trial,iterations,total_ms,us_per_launch\n");
    for (int m = 0; m < 3; ++m) {
        size_t bytes = (size_t)mem_sizes[m] * MIB;
        unsigned char *memory = NULL;
        if (bytes) {
            memory = mmap(NULL, bytes, PROT_READ | PROT_WRITE,
                          MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            if (memory == MAP_FAILED) fail("mmap parent allocation");
            /* Commit every page so parent memory footprint actually grows. */
            long page = sysconf(_SC_PAGESIZE);
            if (page <= 0) fail("sysconf page size");
            for (size_t p = 0; p < bytes; p += (size_t)page) memory[p] = (unsigned char)(p / (size_t)page);
        }
        for (int t = 0; t < trials; ++t) {
            for (int j = 0; j < 3; ++j) {
                int mode = (t + j) % 3; /* rotate order */
                for (int warm=0; warm<2; ++warm) launch_once(mode);
                double start = now_ms();
                for (int i=0; i<iterations; ++i) launch_once(mode);
                double total = now_ms() - start;
                if (total <= 0) { fprintf(stderr, "Invalid timer result\n"); return 1; }
                printf("%s,%d,%d,%d,%.6f,%.6f\n", names[mode], mem_sizes[m], t+1,
                       iterations, total, total * 1000.0 / (double)iterations);
                fflush(stdout);
            }
        }
        if (memory && munmap(memory, bytes)) fail("munmap parent memory");
        fprintf(stderr, "Process creation completed: parent allocation %d MiB\n", mem_sizes[m]);
    }
    fprintf(stderr, "Process validation: all commands exited successfully\n");
    return 0;
}
