/*
 * shell.c — the core of a UNIX shell in ~200 lines.
 *
 * For a pipeline "a | b | c" the shell:
 *   1. creates N-1 pipes,
 *   2. forks one child per command; each child wires stdin/stdout to the right pipe ends with dup2(), applies its
 *      < > >> redirections, closes every pipe fd it doesn't need, then execvp()s the program,
 *   3. closes all pipe fds in the parent (or the readers never see EOF), and
 *   4. waits for every child, reporting the status of the last one.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "shell.h"

#define MAX_TOKENS 128
#define MAX_CMDS 16

enum { T_WORD, T_PIPE, T_IN, T_OUT, T_APPEND };
struct token { int type; char *text; };

struct command {
    char *argv[MAX_TOKENS];
    int argc;
    char *in, *out;
    int append;
};

/* Splits the line into words and operators. Quotes group words; no variables or globbing. */
static int tokenize(const char *line, struct token *toks, char *buf)
{
    int n = 0;
    const char *p = line;
    char *w = buf;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\n') p++;
        if (!*p) break;
        if (n == MAX_TOKENS) return -1;
        if (*p == '|') { toks[n++] = (struct token){T_PIPE, NULL}; p++; continue; }
        if (*p == '<') { toks[n++] = (struct token){T_IN, NULL}; p++; continue; }
        if (*p == '>') {
            if (p[1] == '>') { toks[n++] = (struct token){T_APPEND, NULL}; p += 2; }
            else { toks[n++] = (struct token){T_OUT, NULL}; p++; }
            continue;
        }
        toks[n].type = T_WORD;
        toks[n].text = w;
        while (*p && !strchr(" \t\n|<>", *p)) {
            if (*p == '\'' || *p == '"') {
                char q = *p++;
                while (*p && *p != q) *w++ = *p++;
                if (*p != q) return -1;               /* unterminated quote */
                p++;
            } else {
                *w++ = *p++;
            }
        }
        *w++ = '\0';
        n++;
    }
    return n;
}

static int parse(struct token *toks, int n, struct command *cmds)
{
    int nc = 0;
    memset(&cmds[0], 0, sizeof cmds[0]);
    for (int i = 0; i < n; i++) {
        struct command *c = &cmds[nc];
        switch (toks[i].type) {
        case T_WORD: c->argv[c->argc++] = toks[i].text; break;
        case T_PIPE:
            if (c->argc == 0 || nc + 1 == MAX_CMDS) return -1;
            memset(&cmds[++nc], 0, sizeof cmds[0]);
            break;
        default:
            if (i + 1 >= n || toks[i + 1].type != T_WORD) return -1;   /* redirection needs a file name */
            if (toks[i].type == T_IN) c->in = toks[i + 1].text;
            else { c->out = toks[i + 1].text; c->append = toks[i].type == T_APPEND; }
            i++;
        }
    }
    if (cmds[nc].argc == 0) return nc == 0 && n == 0 ? 0 : -1;
    return nc + 1;
}

static void redirect_or_die(const char *path, int flags, int target)
{
    int fd = open(path, flags, 0644);
    if (fd < 0) { fprintf(stderr, "msh: %s: %s\n", path, strerror(errno)); _exit(1); }
    dup2(fd, target);
    close(fd);
}

int shell_run(const char *line, int *want_exit)
{
    struct token toks[MAX_TOKENS];
    struct command cmds[MAX_CMDS];
    char *buf = malloc(strlen(line) + 1);
    int n = tokenize(line, toks, buf);
    int nc = n < 0 ? -1 : parse(toks, n, cmds);
    if (nc < 0) { fprintf(stderr, "msh: syntax error\n"); free(buf); return 2; }
    if (nc == 0) { free(buf); return 0; }

    /* builtins must run in the shell itself: a child's chdir or exit would not affect us */
    if (nc == 1 && strcmp(cmds[0].argv[0], "cd") == 0) {
        const char *dir = cmds[0].argc > 1 ? cmds[0].argv[1] : getenv("HOME");
        int st = (dir && chdir(dir) == 0) ? 0 : 1;
        if (st) fprintf(stderr, "msh: cd: %s: %s\n", dir ? dir : "", strerror(errno));
        free(buf);
        return st;
    }
    if (nc == 1 && strcmp(cmds[0].argv[0], "exit") == 0) {
        if (want_exit) *want_exit = 1;
        int st = cmds[0].argc > 1 ? atoi(cmds[0].argv[1]) : 0;
        free(buf);
        return st;
    }

    int pipes[MAX_CMDS][2];
    for (int i = 0; i < nc - 1; i++)
        if (pipe2(pipes[i], O_CLOEXEC) < 0) { perror("pipe"); free(buf); return 1; }

    pid_t pids[MAX_CMDS];
    for (int i = 0; i < nc; i++) {
        pids[i] = fork();
        if (pids[i] < 0) { perror("fork"); pids[i] = 0; continue; }
        if (pids[i] == 0) {
            if (i > 0) dup2(pipes[i - 1][0], STDIN_FILENO);          /* read from the previous command */
            if (i < nc - 1) dup2(pipes[i][1], STDOUT_FILENO);         /* write to the next command */
            if (cmds[i].in) redirect_or_die(cmds[i].in, O_RDONLY, STDIN_FILENO);
            if (cmds[i].out)
                redirect_or_die(cmds[i].out, O_WRONLY | O_CREAT | (cmds[i].append ? O_APPEND : O_TRUNC), STDOUT_FILENO);
            /* the pipe fds are O_CLOEXEC: exec closes the originals, the dup2'd copies (0 and 1) survive */
            cmds[i].argv[cmds[i].argc] = NULL;
            execvp(cmds[i].argv[0], cmds[i].argv);
            int code = errno == ENOENT ? 127 : 126;
            fprintf(stderr, "msh: %s: %s\n", cmds[i].argv[0], code == 127 ? "command not found" : strerror(errno));
            _exit(code);                                              /* _exit: don't flush the parent's stdio buffers twice */
        }
    }

    for (int i = 0; i < nc - 1; i++) { close(pipes[i][0]); close(pipes[i][1]); }

    int status = 0, last = 0;
    for (int i = 0; i < nc; i++) {
        if (pids[i] <= 0) continue;
        waitpid(pids[i], &status, 0);
        if (i == nc - 1)
            last = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    }
    free(buf);
    return last;
}
