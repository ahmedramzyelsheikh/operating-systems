/* greet.c — a tiny shared library: compiled -fPIC, linked -shared, loaded at run time with dlopen */
#include <stdio.h>

int greet_calls;                                         /* data in the library: each process gets its own copy */

int greet(const char *who, char *out, int len)
{
    greet_calls++;
    return snprintf(out, (size_t)len, "hello, %s, from a shared library", who);
}
