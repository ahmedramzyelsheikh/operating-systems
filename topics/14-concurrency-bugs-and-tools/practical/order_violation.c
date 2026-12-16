/*
 * Bug 3 — an order violation: the worker assumes `config` is initialised, but main starts the thread FIRST and
 * initialises afterwards. Fixed: publish the config before starting the thread (pthread_create orders the two).
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

struct config { int port; };
static struct config *config;

static void *server(void *arg)
{
    (void)arg;
    usleep(1000);                              /* "it's surely initialised by now": timing is not synchronisation */
    struct config *c = config;                 /* (a spin loop here could even be optimised into an infinite loop) */
    if (c) printf("listening on %d\n", c->port);
    else printf("not configured yet!\n");
    return NULL;
}

int main(void)
{
    static struct config cfg;
    pthread_t t;
#ifdef FIXED
    cfg.port = 8080;
    config = &cfg;                             /* happens-before the thread starts */
    pthread_create(&t, NULL, server, NULL);
#else
    pthread_create(&t, NULL, server, NULL);
    cfg.port = 8080;
    config = &cfg;                             /* unsynchronised publication */
#endif
    pthread_join(t, NULL);
    return 0;
}
