/* test_shell — the shell's behaviour, through files it writes */
#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "check.h"
#include "shell.h"

static char dir[] = "/tmp/msh-test-XXXXXX";

static char *slurp(const char *name)
{
    static char buf[4096];
    char path[256];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "r");
    if (!f) return "";
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    buf[n] = '\0';
    fclose(f);
    return buf;
}

int main(void)
{
    CHECK(mkdtemp(dir) != NULL, "mkdtemp");
    CHECK_EQ_INT(shell_run("cd /tmp", NULL), 0);
    char cd[300];
    snprintf(cd, sizeof cd, "cd %s", dir);
    CHECK_EQ_INT(shell_run(cd, NULL), 0);
    char cwd[PATH_MAX];
    CHECK(getcwd(cwd, sizeof cwd) && strcmp(cwd, dir) == 0, "cd is a builtin: our own cwd changed to %s", cwd);

    CHECK_EQ_INT(shell_run("echo hello world > out.txt", NULL), 0);
    CHECK(strcmp(slurp("out.txt"), "hello world\n") == 0, "redirect >: got '%s'", slurp("out.txt"));

    shell_run("echo again >> out.txt", NULL);
    CHECK(strcmp(slurp("out.txt"), "hello world\nagain\n") == 0, "append >>");

    shell_run("printf 'pear\\napple\\nfig\\n' > fruit.txt", NULL);
    CHECK_EQ_INT(shell_run("sort < fruit.txt | head -n 2 | tr a-z A-Z > top.txt", NULL), 0);
    CHECK(strcmp(slurp("top.txt"), "APPLE\nFIG\n") == 0, "3-stage pipeline: got '%s'", slurp("top.txt"));

    shell_run("echo 'single  quoted' \"double  quoted\" > q.txt", NULL);
    CHECK(strcmp(slurp("q.txt"), "single  quoted double  quoted\n") == 0, "quotes keep spaces: '%s'", slurp("q.txt"));

    CHECK_EQ_INT(shell_run("false", NULL), 1);
    CHECK_EQ_INT(shell_run("true | false", NULL), 1);                 /* a pipeline's status is the last command's */
    CHECK_EQ_INT(shell_run("false | true", NULL), 0);
    CHECK_EQ_INT(shell_run("no-such-command-xyz", NULL), 127);
    CHECK_EQ_INT(shell_run("sh -c 'kill -TERM $$'", NULL), 128 + 15);
    CHECK_EQ_INT(shell_run("echo a |", NULL), 2);                     /* syntax error */

    int want_exit = 0;
    CHECK_EQ_INT(shell_run("exit 3", &want_exit), 3);
    CHECK(want_exit == 1, "exit builtin requests exit");

    /* every child was reaped: no zombies left behind */
    errno = 0;
    CHECK(waitpid(-1, NULL, WNOHANG) == -1 && errno == ECHILD, "no unreaped children");

    char cleanup[300];
    snprintf(cleanup, sizeof cleanup, "rm -rf %s", dir);
    shell_run("cd /", NULL);
    shell_run(cleanup, NULL);
    return check_done();
}
