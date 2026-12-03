#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/sendfile.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

/* COSC 430, Phase 2: compare four methods for copying the same files.
 * Reported time includes open/copy/close, but excludes source generation,
 * content verification and unlink. No fsync is used; this is page-cache I/O.
 */
#define CHUNK (64U * 1024U)
#define MIB (1024ULL * 1024ULL)

static void fail(const char *msg) { perror(msg); exit(EXIT_FAILURE); }
static double now_ms(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) fail("clock_gettime");
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1000000.0;
}
static void check_close(int fd) { if (close(fd) != 0) fail("close"); }
static void write_all(int fd, const void *buf, size_t n) {
    const unsigned char *p = buf;
    while (n) {
        ssize_t w = write(fd, p, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) fail("write");
        n -= (size_t)w; p += w;
    }
}
static void create_source(const char *path, size_t bytes) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) fail("open source");
    unsigned char buf[CHUNK];
    uint32_t state = 0x9e3779b9U;
    size_t written = 0;
    while (written < bytes) {
        size_t n = (bytes - written < CHUNK) ? bytes - written : CHUNK;
        for (size_t i=0; i<n; ++i) {
            state = state * 1664525U + 1013904223U;
            buf[i] = (unsigned char)(state >> 24);
        }
        write_all(fd, buf, n); written += n;
    }
    check_close(fd);
}
static void copy_unbuffered(const char *src, const char *dst) {
    int in = open(src, O_RDONLY);
    if (in < 0) fail("open input");
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (out < 0) fail("open output");
    unsigned char buf[CHUNK];
    for (;;) {
        ssize_t n = read(in, buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) fail("read");
        if (n == 0) break;
        write_all(out, buf, (size_t)n);
    }
    check_close(out); check_close(in);
}
static void copy_buffered(const char *src, const char *dst) {
    FILE *in = fopen(src, "rb");
    if (!in) fail("fopen source");
    FILE *out = fopen(dst, "wb");
    if (!out) fail("fopen destination");
    unsigned char *buf = malloc(CHUNK);
    if (!buf) fail("malloc");
    /* Explicit 64 KiB transfer chunks for both stdio and POSIX I/O. */
    for (;;) {
        size_t n = fread(buf, 1, CHUNK, in);
        if (n && fwrite(buf, 1, n, out) != n) fail("fwrite");
        if (n < CHUNK) {
            if (ferror(in)) fail("fread");
            break;
        }
    }
    free(buf);
    if (fclose(out) != 0) fail("fclose destination");
    if (fclose(in) != 0) fail("fclose source");
}
static void copy_mmap(const char *src, const char *dst, size_t bytes) {
    int in = open(src, O_RDONLY);
    if (in < 0) fail("open mmap source");
    int out = open(dst, O_RDWR | O_CREAT | O_TRUNC, 0600);
    if (out < 0) fail("open mmap destination");
    if (ftruncate(out, (off_t)bytes) < 0) fail("ftruncate");
    void *from = mmap(NULL, bytes, PROT_READ, MAP_PRIVATE, in, 0);
    if (from == MAP_FAILED) fail("mmap source");
    void *to = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, out, 0);
    if (to == MAP_FAILED) fail("mmap destination");
    memcpy(to, from, bytes);
    if (munmap(to, bytes)) fail("munmap destination");
    if (munmap(from, bytes)) fail("munmap source");
    check_close(out); check_close(in);
}
static void copy_sendfile(const char *src, const char *dst, size_t bytes) {
    int in = open(src, O_RDONLY);
    if (in < 0) fail("open sendfile source");
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (out < 0) fail("open sendfile destination");
    off_t offset = 0;
    size_t remaining = bytes;
    while (remaining) {
        size_t wanted = remaining < MIB ? remaining : MIB;
        ssize_t n = sendfile(out, in, &offset, wanted);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) fail("sendfile");
        remaining -= (size_t)n;
    }
    check_close(out); check_close(in);
}
static bool verify_equal(const char *src, const char *dst) {
    int in = open(src, O_RDONLY), out = open(dst, O_RDONLY);
    if (in < 0 || out < 0) fail("open verification file");
    unsigned char a[CHUNK], b[CHUNK];
    bool equal = true;
    for (;;) {
        ssize_t na = read(in, a, sizeof(a));
        ssize_t nb = read(out, b, sizeof(b));
        if (na < 0 || nb < 0) fail("verification read");
        if (na != nb || (na > 0 && memcmp(a, b, (size_t)na))) { equal = false; break; }
        if (na == 0) break;
    }
    check_close(in); check_close(out);
    return equal;
}
int main(int argc, char **argv) {
    bool quick = (argc == 2 && strcmp(argv[1], "--quick") == 0);
    if (argc > 2 || (argc == 2 && !quick)) {
        fprintf(stderr, "Usage: %s [--quick]\n", argv[0]); return 2;
    }
    const int trials = quick ? 3 : 7;
    const int sizes[] = {1, 8, 32};
    const char *names[] = {"read_write", "fread_fwrite", "mmap", "sendfile"};
    if (mkdir("results", 0700) != 0 && errno != EEXIST) fail("mkdir results");
    if (mkdir("results/work_io", 0700) != 0 && errno != EEXIST) fail("mkdir work_io");
    printf("method,size_mib,trial,elapsed_ms,throughput_mib_s\n");
    for (size_t s = 0; s < 3; ++s) {
        size_t bytes = (size_t)sizes[s] * MIB;
        char src[200], dst[200];
        snprintf(src, sizeof(src), "results/work_io/source_%d.bin", sizes[s]);
        snprintf(dst, sizeof(dst), "results/work_io/destination.bin");
        create_source(src, bytes);
        for (int t = 0; t < trials; ++t) {
            for (int j = 0; j < 4; ++j) {
                int method = (t + j) % 4; /* rotate order to reduce order bias */
                double start = now_ms();
                switch (method) {
                    case 0: copy_unbuffered(src, dst); break;
                    case 1: copy_buffered(src, dst); break;
                    case 2: copy_mmap(src, dst, bytes); break;
                    case 3: copy_sendfile(src, dst, bytes); break;
                }
                double elapsed = now_ms() - start;
                if (elapsed <= 0) { fprintf(stderr, "Invalid timer result\n"); return 1; }
                /* Full verification takes place OUTSIDE the timed interval. */
                if (!verify_equal(src, dst)) {
                    fprintf(stderr, "Data mismatch: %s, %d MiB, trial %d\n", names[method], sizes[s], t+1);
                    return 1;
                }
                printf("%s,%d,%d,%.6f,%.6f\n", names[method], sizes[s], t+1,
                       elapsed, (double)sizes[s] * 1000.0 / elapsed);
                fflush(stdout);
                if (unlink(dst) < 0) fail("unlink destination");
            }
        }
        if (unlink(src) < 0) fail("unlink source");
        fprintf(stderr, "I/O completed: %d MiB, %d trials per method\n", sizes[s], trials);
    }
    fprintf(stderr, "I/O verification: all destination files matched their sources\n");
    return 0;
}
