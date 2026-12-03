/*
 * COSC 430 - Enhanced smallsh (Phase 1)
 *
 * Features: external commands via fork/execvp, ; and & separators,
 * foreground/background jobs, process groups, Ctrl+C/Ctrl+Z, and built-ins
 * jobs, bg, fg, kill, cd, exit. Pipes/redirection are not part of Phase 1.
 */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define MAX_LINE 4096
#define MAX_ARGS 128
#define MAX_JOBS 64

/* One process is launched per job; this assignment does not require pipes. */
typedef enum { RUNNING, STOPPED } job_state_t;
typedef struct {
    bool used;
    int id;
    pid_t pgid;
    job_state_t state;
    char command[MAX_LINE + 1];
} job_t;

static job_t jobs[MAX_JOBS];
static int next_job_id = 1;
static int shell_terminal = STDIN_FILENO;
static pid_t shell_pgid;
static bool interactive;
static struct termios shell_tmodes;
static volatile sig_atomic_t sigchld_seen = 0;
static volatile sig_atomic_t sigint_seen = 0;

/* A signal handler must only perform async-signal-safe operations. */
static void on_sigchld(int signal_number) {
    (void)signal_number;
    sigchld_seen = 1;
}

static void on_sigint(int signal_number) {
    (void)signal_number;
    sigint_seen = 1;
    /* At the prompt: start a clean new line. The shell remains alive. */
    const char newline = '\n';
    (void)write(STDOUT_FILENO, &newline, 1);
}

static void install_signal(int signum, void (*handler)(int), int flags) {
    struct sigaction action;
    memset(&action, 0, sizeof(action));
    action.sa_handler = handler;
    action.sa_flags = flags;
    sigemptyset(&action.sa_mask);
    if (sigaction(signum, &action, NULL) < 0) {
        perror("sigaction");
        exit(EXIT_FAILURE);
    }
}

static void initialize_shell(void) {
    interactive = isatty(shell_terminal) != 0;
    shell_pgid = getpid();

    if (interactive) {
        /* Only an actual foreground shell can take control of the terminal. */
        while (tcgetpgrp(shell_terminal) != (shell_pgid = getpgrp())) {
            if (kill(-shell_pgid, SIGTTIN) < 0) {
                perror("foreground shell check");
                exit(EXIT_FAILURE);
            }
        }
    }

    install_signal(SIGINT, on_sigint, 0);  /* No SA_RESTART: interrupt getline. */
    install_signal(SIGQUIT, SIG_IGN, 0);
    install_signal(SIGTSTP, SIG_IGN, 0);
    install_signal(SIGTTIN, SIG_IGN, 0);
    install_signal(SIGTTOU, SIG_IGN, 0);
    install_signal(SIGCHLD, on_sigchld, SA_NOCLDSTOP);

    if (interactive) {
        /* In some launch contexts the shell already leads its process group. */
        if (setpgid(0, 0) < 0 && errno != EACCES && errno != EPERM) {
            perror("setpgid(shell)");
            exit(EXIT_FAILURE);
        }
        shell_pgid = getpgrp();
        if (tcsetpgrp(shell_terminal, shell_pgid) < 0) {
            perror("tcsetpgrp(shell)");
            exit(EXIT_FAILURE);
        }
        if (tcgetattr(shell_terminal, &shell_tmodes) < 0) {
            perror("tcgetattr");
            exit(EXIT_FAILURE);
        }
    }
}

static job_t *find_job_id(int id) {
    for (size_t i = 0; i < MAX_JOBS; ++i)
        if (jobs[i].used && jobs[i].id == id) return &jobs[i];
    return NULL;
}

static job_t *find_job_pgid(pid_t pgid) {
    for (size_t i = 0; i < MAX_JOBS; ++i)
        if (jobs[i].used && jobs[i].pgid == pgid) return &jobs[i];
    return NULL;
}

static job_t *most_recent_job(bool stopped_only) {
    job_t *best = NULL;
    for (size_t i = 0; i < MAX_JOBS; ++i) {
        if (!jobs[i].used) continue;
        if (stopped_only && jobs[i].state != STOPPED) continue;
        if (best == NULL || jobs[i].id > best->id) best = &jobs[i];
    }
    return best;
}

static job_t *add_job(pid_t pgid, const char *command) {
    for (size_t i = 0; i < MAX_JOBS; ++i) {
        if (!jobs[i].used) {
            jobs[i].used = true;
            jobs[i].id = next_job_id++;
            jobs[i].pgid = pgid;
            jobs[i].state = RUNNING;
            snprintf(jobs[i].command, sizeof(jobs[i].command), "%s", command);
            return &jobs[i];
        }
    }
    return NULL;
}

static void remove_job(job_t *job) {
    if (job) job->used = false;
}

/* Called in normal program context, never in a signal handler. */
static void record_status(pid_t pid, int status, bool notify) {
    job_t *job = find_job_pgid(pid);
    if (job == NULL) return;
    if (WIFSTOPPED(status)) {
        job->state = STOPPED;
        if (notify) printf("\n[%d] Stopped    %s\n", job->id, job->command);
    } else if (WIFCONTINUED(status)) {
        job->state = RUNNING;
    } else if (WIFEXITED(status) || WIFSIGNALED(status)) {
        if (notify) {
            if (WIFSIGNALED(status))
                printf("\n[%d] Terminated (signal %d) %s\n", job->id,
                       WTERMSIG(status), job->command);
            else
                printf("\n[%d] Done (exit %d) %s\n", job->id,
                       WEXITSTATUS(status), job->command);
        }
        remove_job(job);
    }
}

static void reap_background_jobs(void) {
    int status;
    pid_t pid;
    while ((pid = waitpid(-1, &status, WNOHANG | WUNTRACED | WCONTINUED)) > 0)
        record_status(pid, status, true);
    sigchld_seen = 0;
    if (pid < 0 && errno != ECHILD && errno != EINTR)
        perror("waitpid(background)");
    fflush(stdout);
}

static void restore_shell_terminal(void) {
    if (!interactive) return;
    if (tcsetpgrp(shell_terminal, shell_pgid) < 0) perror("tcsetpgrp(shell)");
    if (tcsetattr(shell_terminal, TCSADRAIN, &shell_tmodes) < 0)
        perror("tcsetattr(shell)");
}

static void wait_for_foreground(job_t *job) {
    const pid_t pgid = job->pgid;
    int status;
    pid_t result;
    for (;;) {
        result = waitpid(-pgid, &status, WUNTRACED);
        if (result < 0 && errno == EINTR) continue;
        if (result < 0) {
            if (errno != ECHILD) perror("waitpid(foreground)");
            /* If another code path reaped the child, avoid stale entries. */
            job_t *remaining = find_job_pgid(pgid);
            if (remaining != NULL) remove_job(remaining);
            break;
        }
        if (WIFSTOPPED(status)) {
            record_status(result, status, true);
            break;
        }
        if (WIFEXITED(status) || WIFSIGNALED(status)) {
            /* Foreground completion does not print a background Done notice. */
            if (WIFSIGNALED(status))
                printf("Terminated by signal %d\n", WTERMSIG(status));
            record_status(result, status, false);
            break;
        }
    }
    restore_shell_terminal();
    reap_background_jobs();
}

static bool parse_positive_id(const char *s, long *value) {
    if (s == NULL || *s == '\0') return false;
    errno = 0;
    char *end;
    long n = strtol(s, &end, 10);
    if (errno || *end != '\0' || n <= 0 || n > INT_MAX) return false;
    *value = n;
    return true;
}

/* Select jobs with %job-number, plain pid/pgid, or most recent job. */
static job_t *select_job(const char *argument, bool prefer_stopped) {
    if (argument == NULL) {
        job_t *job = most_recent_job(prefer_stopped);
        if (!job && prefer_stopped) job = most_recent_job(false);
        return job;
    }
    long number;
    if (*argument == '%') {
        if (!parse_positive_id(argument + 1, &number)) return NULL;
        return find_job_id((int)number);
    }
    if (!parse_positive_id(argument, &number)) return NULL;
    return find_job_pgid((pid_t)number);
}

static bool parse_signal_name(const char *text, int *signum) {
    if (*text != '-') return false;
    ++text;
    if (strncmp(text, "SIG", 3) == 0) text += 3;
    long number;
    if (parse_positive_id(text, &number)) {
        if (number > 64) return false; /* Linux signals 1..64 */
        *signum = (int)number;
        return true;
    }
    struct { const char *name; int value; } names[] = {
        {"TERM", SIGTERM}, {"KILL", SIGKILL}, {"INT", SIGINT},
        {"STOP", SIGSTOP}, {"CONT", SIGCONT}, {"HUP", SIGHUP},
        {"TSTP", SIGTSTP}, {"QUIT", SIGQUIT}
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        if (strcmp(text, names[i].name) == 0) {
            *signum = names[i].value;
            return true;
        }
    }
    return false;
}

static void builtin_jobs(void) {
    reap_background_jobs();
    for (size_t i = 0; i < MAX_JOBS; ++i) {
        if (jobs[i].used)
            printf("[%d] %-8s pgid=%ld %s\n", jobs[i].id,
                   jobs[i].state == STOPPED ? "Stopped" : "Running",
                   (long)jobs[i].pgid, jobs[i].command);
    }
}

static void builtin_bg(const char *arg) {
    reap_background_jobs();
    job_t *job = select_job(arg, true);
    if (!job) { fprintf(stderr, "bg: job not found (try jobs)\n"); return; }
    if (kill(-job->pgid, SIGCONT) < 0) {
        perror("bg: SIGCONT"); return;
    }
    job->state = RUNNING;
    printf("[%d] Running    %s &\n", job->id, job->command);
}

static void builtin_fg(const char *arg) {
    reap_background_jobs();
    job_t *job = select_job(arg, false);
    if (!job) { fprintf(stderr, "fg: job not found (try jobs)\n"); return; }
    pid_t pgid = job->pgid;
    if (interactive && tcsetpgrp(shell_terminal, pgid) < 0) {
        perror("fg: tcsetpgrp"); return;
    }
    if (kill(-pgid, SIGCONT) < 0) {
        perror("fg: SIGCONT");
        restore_shell_terminal();
        return;
    }
    job->state = RUNNING;
    wait_for_foreground(job);
}

static void builtin_kill(char *const argv[], int argc) {
    int signo = SIGTERM;
    int pos = 1;
    if (argc >= 2 && argv[1][0] == '-') {
        if (!parse_signal_name(argv[1], &signo)) {
            fprintf(stderr, "kill: invalid signal %s\n", argv[1]); return;
        }
        pos++;
    }
    if (argc != pos + 1) {
        fprintf(stderr, "usage: kill [-SIGNAL] %%job|pid\n"); return;
    }
    const char *target = argv[pos];
    long number;
    pid_t destination;
    if (target[0] == '%') {
        job_t *job = select_job(target, false);
        if (!job) { fprintf(stderr, "kill: job not found\n"); return; }
        destination = -job->pgid;
    } else {
        if (!parse_positive_id(target, &number)) {
            fprintf(stderr, "kill: invalid pid\n"); return;
        }
        destination = (pid_t)number;
        if (destination == getpid()) {
            fprintf(stderr, "kill: refusing to signal this shell\n"); return;
        }
    }
    if (kill(destination, signo) < 0) perror("kill");
}

static void terminate_remaining_jobs(void) {
    reap_background_jobs();
    for (size_t i = 0; i < MAX_JOBS; ++i) {
        if (!jobs[i].used) continue;
        (void)kill(-jobs[i].pgid, SIGHUP);
        if (jobs[i].state == STOPPED) (void)kill(-jobs[i].pgid, SIGCONT);
    }
}

/* Returns true if the shell should exit. */
static bool run_builtin(char *const argv[], int argc, bool background) {
    const char *name = argv[0];
    bool builtin = strcmp(name, "jobs") == 0 || strcmp(name, "bg") == 0 ||
                   strcmp(name, "fg") == 0 || strcmp(name, "kill") == 0 ||
                   strcmp(name, "cd") == 0 || strcmp(name, "exit") == 0;
    if (!builtin) return false;
    if (background) {
        fprintf(stderr, "%s: built-in commands cannot run in background\n", name);
        return false;
    }
    if (strcmp(name, "jobs") == 0) builtin_jobs();
    else if (strcmp(name, "bg") == 0) {
        if (argc > 2) fprintf(stderr, "usage: bg [%%job|pgid]\n");
        else builtin_bg(argc == 2 ? argv[1] : NULL);
    } else if (strcmp(name, "fg") == 0) {
        if (argc > 2) fprintf(stderr, "usage: fg [%%job|pgid]\n");
        else builtin_fg(argc == 2 ? argv[1] : NULL);
    } else if (strcmp(name, "kill") == 0) builtin_kill(argv, argc);
    else if (strcmp(name, "cd") == 0) {
        if (argc > 2) fprintf(stderr, "usage: cd [directory]\n");
        else {
            const char *dir = argc == 2 ? argv[1] : getenv("HOME");
            if (dir == NULL || chdir(dir) < 0) perror("cd");
        }
    } else if (strcmp(name, "exit") == 0) {
        if (argc != 1) fprintf(stderr, "usage: exit\n");
        else { terminate_remaining_jobs(); exit(EXIT_SUCCESS); }
    }
    return true;
}

static void child_restore_signals(void) {
    int list[] = {SIGINT, SIGQUIT, SIGTSTP, SIGTTIN, SIGTTOU, SIGCHLD};
    for (size_t i = 0; i < sizeof(list) / sizeof(list[0]); ++i)
        install_signal(list[i], SIG_DFL, 0);
}

/* Run a command and manage its process group. */
static void runcommand(char *const argv[], const char *command, bool background) {
    sigset_t chld_mask, old_mask;
    sigemptyset(&chld_mask);
    sigaddset(&chld_mask, SIGCHLD);
    if (sigprocmask(SIG_BLOCK, &chld_mask, &old_mask) < 0) {
        perror("sigprocmask"); return;
    }
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        (void)sigprocmask(SIG_SETMASK, &old_mask, NULL);
        return;
    }
    if (pid == 0) {
        /* Each job owns a different process group, even without a pipeline. */
        if (setpgid(0, 0) < 0) { perror("setpgid(child)"); _exit(126); }
        if (interactive && !background) {
            if (tcsetpgrp(shell_terminal, getpid()) < 0) {
                perror("tcsetpgrp(child)"); _exit(126);
            }
        }
        child_restore_signals();
        (void)sigprocmask(SIG_SETMASK, &old_mask, NULL);
        execvp(argv[0], argv);
        perror(argv[0]);
        _exit(127);
    }
    if (setpgid(pid, pid) < 0 && errno != EACCES && errno != ESRCH)
        perror("setpgid(parent)");
    job_t *job = add_job(pid, command);
    if (job == NULL) {
        fprintf(stderr, "smallsh: job table full\n");
        (void)kill(-pid, SIGTERM);
        (void)sigprocmask(SIG_SETMASK, &old_mask, NULL);
        (void)waitpid(pid, NULL, 0);
        return;
    }
    if (!background && interactive && tcsetpgrp(shell_terminal, pid) < 0)
        perror("tcsetpgrp(job)");
    (void)sigprocmask(SIG_SETMASK, &old_mask, NULL);
    if (background) {
        printf("[%d] %ld\n", job->id, (long)job->pgid);
    } else {
        wait_for_foreground(job);
    }
}

typedef enum { TOKEN_END, TOKEN_WORD, TOKEN_AMP, TOKEN_SEMI, TOKEN_ERROR } token_kind_t;
typedef struct { const char *cursor; } lexer_t;

/* Read a token, including quoted text and escaped characters. */
static token_kind_t gettok(lexer_t *lexer, char *out, size_t out_capacity) {
    const char *p = lexer->cursor;
    while (*p && isspace((unsigned char)*p)) p++;
    if (*p == '\0' || *p == '#') { lexer->cursor = p; return TOKEN_END; }
    if (*p == '&' || *p == ';') {
        token_kind_t kind = *p == '&' ? TOKEN_AMP : TOKEN_SEMI;
        lexer->cursor = p + 1;
        return kind;
    }
    char quote = '\0';
    size_t length = 0;
    bool started = false;
    while (*p) {
        char c = *p;
        if (quote == '\0' && (isspace((unsigned char)c) || c == '&' || c == ';'))
            break;
        started = true;
        if (c == '\\' && p[1] != '\0' && quote != '\'') {
            c = p[1]; p += 2;
        } else if ((c == '\'' || c == '"') && quote == '\0') {
            quote = c; p++; continue;
        } else if (c == quote) {
            quote = '\0'; p++; continue;
        } else {
            p++;
        }
        if (length + 1 >= out_capacity) {
            fprintf(stderr, "smallsh: argument too long\n"); return TOKEN_ERROR;
        }
        out[length++] = c;
    }
    if (quote != '\0') {
        fprintf(stderr, "smallsh: unmatched quotation mark\n"); return TOKEN_ERROR;
    }
    if (!started) return TOKEN_ERROR;
    out[length] = '\0';
    lexer->cursor = p;
    return TOKEN_WORD;
}

/* Split the input into commands and execute them. */
static void procline(char *input) {
    lexer_t lexer = {.cursor = input};
    char *args[MAX_ARGS + 1];
    char token[MAX_LINE + 1];
    int argc = 0;
    char command[MAX_LINE + 1] = "";
    while (true) {
        token_kind_t kind = gettok(&lexer, token, sizeof(token));
        if (kind == TOKEN_ERROR) break;
        if (kind == TOKEN_WORD) {
            if (argc >= MAX_ARGS) {
                fprintf(stderr, "smallsh: too many arguments\n"); break;
            }
            args[argc] = strdup(token);
            if (args[argc] == NULL) { perror("strdup"); break; }
            argc++;
            if (strlen(command) + strlen(token) + 2 <= sizeof(command)) {
                if (*command) strcat(command, " ");
                strcat(command, token);
            }
            continue;
        }
        if (argc > 0) {
            bool background = kind == TOKEN_AMP;
            args[argc] = NULL;
            if (!run_builtin(args, argc, background)) {
                /* Don't run built-ins as external commands after & errors. */
                bool is_builtin = strcmp(args[0], "jobs") == 0 ||
                    strcmp(args[0], "bg") == 0 || strcmp(args[0], "fg") == 0 ||
                    strcmp(args[0], "kill") == 0 || strcmp(args[0], "cd") == 0 ||
                    strcmp(args[0], "exit") == 0;
                if (!is_builtin) runcommand(args, command, background);
            }
        }
        for (int i = 0; i < argc; ++i) free(args[i]);
        argc = 0;
        command[0] = '\0';
        if (kind == TOKEN_END) break;
    }
    for (int i = 0; i < argc; ++i) free(args[i]);
}

int main(void) {
    initialize_shell();
    char *line = NULL;
    size_t capacity = 0;
    for (;;) {
        reap_background_jobs();
        if (interactive) {
            printf("smallsh$ ");
            fflush(stdout);
        }
        errno = 0;
        ssize_t nread = getline(&line, &capacity, stdin);
        if (nread < 0) {
            if (errno == EINTR) {
                clearerr(stdin);
                if (sigchld_seen) reap_background_jobs();
                sigint_seen = 0;
                continue;
            }
            if (feof(stdin)) {
                if (interactive) putchar('\n');
                break;
            }
            perror("getline");
            break;
        }
        sigint_seen = 0;
        if (nread > MAX_LINE) {
            fprintf(stderr, "smallsh: input line exceeds %d bytes\n", MAX_LINE);
            continue;
        }
        procline(line);
    }
    free(line);
    terminate_remaining_jobs();
    return EXIT_SUCCESS;
}
