/* msh — a minimal interactive shell: `bin/msh`, then try  ls -l | grep c | wc -l > count.txt  */
#include <stdio.h>
#include <unistd.h>
#include "shell.h"

int main(void)
{
    char line[4096];
    int status = 0, want_exit = 0, interactive = isatty(STDIN_FILENO);
    while (!want_exit) {
        if (interactive) { printf("msh[%d]$ ", status); fflush(stdout); }
        if (!fgets(line, sizeof line, stdin)) break;
        status = shell_run(line, &want_exit);
    }
    return status;
}
