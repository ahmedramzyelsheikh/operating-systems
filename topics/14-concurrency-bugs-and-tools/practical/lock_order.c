/*
 * Bug 4 — a lock-order inversion: transfer(a→b) locks a then b, transfer(b→a) locks b then a.
 * The two calls run one after the other here, so nothing hangs, but ThreadSanitizer (like lockdep, topic 12) sees
 * both orders and reports the potential deadlock. Fixed: always lock the lower-addressed account first.
 */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>

struct account { pthread_mutex_t m; long balance; };
static struct account a = { PTHREAD_MUTEX_INITIALIZER, 100 }, b = { PTHREAD_MUTEX_INITIALIZER, 100 };
struct move { struct account *from, *to; long amount; };

static void *transfer(void *arg)
{
    struct move *mv = arg;
    struct account *first = mv->from, *second = mv->to;
#ifdef FIXED
    if ((uintptr_t)first > (uintptr_t)second) { struct account *t = first; first = second; second = t; }
#endif
    pthread_mutex_lock(&first->m);
    pthread_mutex_lock(&second->m);
    mv->from->balance -= mv->amount;
    mv->to->balance += mv->amount;
    pthread_mutex_unlock(&second->m);
    pthread_mutex_unlock(&first->m);
    return NULL;
}

int main(void)
{
    struct move m1 = { &a, &b, 10 }, m2 = { &b, &a, 5 };
    pthread_t t;
    pthread_create(&t, NULL, transfer, &m1);
    pthread_join(t, NULL);
    pthread_create(&t, NULL, transfer, &m2);
    pthread_join(t, NULL);
    printf("a=%ld b=%ld\n", a.balance, b.balance);
    return 0;
}
