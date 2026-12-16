/*
 * ctrlc — graceful shutdown done right: the handler only sets a flag (async-signal-safe), the main loop notices it.
 * Run it, press Ctrl-C once (graceful) or twice (immediate).
 */
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static volatile sig_atomic_t stop_requested;

static void on_sigint(int sig)
{
    (void)sig;
    if (stop_requested) _exit(130);                /* second Ctrl-C: leave now */
    stop_requested = 1;
    const char msg[] = "\nfinishing the current item, Ctrl-C again to force\n";
    if (write(STDERR_FILENO, msg, sizeof msg - 1) < 0) {}   /* write() is async-signal-safe, printf() is not */
}

int main(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sigint;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    for (int item = 1; !stop_requested; item++) {
        printf("working on item %d\n", item);
        fflush(stdout);
        sleep(1);                                  /* interrupted early by the signal: sleep returns the time left */
    }
    printf("clean shutdown\n");
    return 0;
}
