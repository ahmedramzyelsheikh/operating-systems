/* whoami — prints its pid; under LD_PRELOAD=bin/libfakepid.so it prints 4242 */
#include <stdio.h>
#include <unistd.h>

int main(void) { printf("%d\n", getpid()); return 0; }
