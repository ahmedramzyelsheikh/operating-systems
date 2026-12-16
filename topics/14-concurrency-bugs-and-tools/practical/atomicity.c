/*
 * Bug 2 — an atomicity violation (the pattern of a real MySQL bug in Lu et al., ASPLOS 2008):
 *     if (log->buf)  fputs(log->buf, ...)      // checked, then used: two separate steps
 * while another thread sets log->buf = NULL in between. Fixed: check and use under one lock.
 */
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

struct logger { pthread_mutex_t m; const char *buf; long written; };
static struct logger lg = { PTHREAD_MUTEX_INITIALIZER, "hello", 0 };

static void *writer(void *arg)
{
    (void)arg;
    for (int i = 0; i < 1000; i++) {
#ifdef FIXED
        pthread_mutex_lock(&lg.m);
#endif
        if (lg.buf) lg.written += lg.buf[0];   /* check-then-act */
#ifdef FIXED
        pthread_mutex_unlock(&lg.m);
#endif
    }
    return NULL;
}

static void *closer(void *arg)
{
    (void)arg;
    usleep(100);
#ifdef FIXED
    pthread_mutex_lock(&lg.m);
#endif
    lg.buf = NULL;                             /* "close the log" */
#ifdef FIXED
    pthread_mutex_unlock(&lg.m);
#endif
    return NULL;
}

int main(void)
{
    pthread_t a, b;
    pthread_create(&a, NULL, writer, NULL);
    pthread_create(&b, NULL, closer, NULL);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    printf("written %ld\n", lg.written);
    return 0;
}
