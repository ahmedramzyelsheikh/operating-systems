/*
 * smash — a classic stack buffer overflow: strcpy of an argument into a 16-byte buffer on the stack.
 * Built twice: with -fstack-protector-all, a canary between the buffer and the return address is checked before the
 * function returns ("*** stack smashing detected ***", SIGABRT); without it, the overwritten return address is used,
 * and the CPU jumps to 0x4141414141414141 ("AAAAAAAA") — a crash here, an exploit if the bytes were chosen carefully.
 */
#include <stdio.h>
#include <string.h>

__attribute__((noinline)) static void greet(const char *name)
{
    char buf[16];
    strcpy(buf, name); /* no bounds check: the bug */
    printf("hello, %s\n", buf);
    fflush(stdout);
}

int main(int argc, char **argv)
{
    greet(argc > 1 ? argv[1] : "world");
    return 0;
}
