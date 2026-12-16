#ifndef SHELL_H
#define SHELL_H

/*
 * Runs one command line and returns its exit status (like $? in sh).
 * Supports: words with 'single' and "double" quotes, pipelines (a | b | c), redirections (< file, > file, >> file),
 * and the builtins cd and exit. Status 127 = command not found, 126 = not executable, 128+n = killed by signal n.
 * If the line was `exit [n]`, *want_exit is set to 1.
 */
int shell_run(const char *line, int *want_exit);

#endif
