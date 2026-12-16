/* Bug 1 — a data race: two threads increment a plain counter. Fixed: an atomic increment. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>

#ifdef FIXED
static atomic_long hits;
#define BUMP() atomic_fetch_add_explicit(&hits, 1, memory_order_relaxed)
#else
static long hits;
#define BUMP() (hits++)
#endif

static void *worker(void *arg) { (void)arg; for (int i = 0; i < 100000; i++) BUMP(); return NULL; }

int main(void)
{
    pthread_t a, b;
    pthread_create(&a, NULL, worker, NULL);
    pthread_create(&b, NULL, worker, NULL);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    printf("hits = %ld (expected 200000)\n", (long)hits);
    return 0;
}
