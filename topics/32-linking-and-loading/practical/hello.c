/* hello.c — built twice: dynamically (needs ld.so and libc.so at run time) and statically (self-contained) */
#include <stdio.h>

int main(void) { puts("hello"); return 0; }
