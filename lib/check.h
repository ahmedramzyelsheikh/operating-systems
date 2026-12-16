/*
 * check.h — a tiny test harness shared by every practical.
 *
 *   CHECK(cond, "message %d", x);   records a failure (and keeps going) if cond is false
 *   CHECK_EQ_INT(a, b);             compares two integers and prints both on failure
 *   SKIP("reason");                 exits with success, printing why the test could not run here
 *   return check_done();            prints a summary; exit code 1 if anything failed
 */
#ifndef OS_CHECK_H
#define OS_CHECK_H

#include <stdio.h>
#include <stdlib.h>

static int check_failures_;
static int check_total_;

#define CHECK(cond, ...)                                                        \
    do {                                                                        \
        check_total_++;                                                         \
        if (!(cond)) {                                                          \
            check_failures_++;                                                  \
            fprintf(stderr, "  FAIL %s:%d: %s — ", __FILE__, __LINE__, #cond);  \
            fprintf(stderr, __VA_ARGS__);                                       \
            fputc('\n', stderr);                                                \
        }                                                                       \
    } while (0)

#define CHECK_EQ_INT(a, b)                                                      \
    do {                                                                        \
        long long a_ = (long long)(a), b_ = (long long)(b);                     \
        CHECK(a_ == b_, "expected %lld, got %lld", b_, a_);                     \
    } while (0)

#define SKIP(...)                                                               \
    do {                                                                        \
        printf("  SKIP: ");                                                     \
        printf(__VA_ARGS__);                                                    \
        putchar('\n');                                                          \
        exit(0);                                                                \
    } while (0)

static inline int check_done(void)
{
    if (check_failures_)
        fprintf(stderr, "  %d of %d checks FAILED\n", check_failures_, check_total_);
    else
        printf("  ok: %d checks passed\n", check_total_);
    return check_failures_ ? 1 : 0;
}

#endif
