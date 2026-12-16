/*
 * test_lockfree — lock-free structures under real concurrency, and what the memory model forbids:
 *   SPSC: 5 million values in order between two threads;
 *   Treiber stack: 4 threads popping and pushing a pool of nodes; nothing lost, nothing duplicated, tags advance;
 *   seqlock: readers never see a torn pair while a writer updates it;
 *   SB litmus: with seq_cst fences, the "both zero" outcome never happens.
 */
#define LITMUS_NO_MAIN
#include <pthread.h>
#include <stdlib.h>
#include "check.h"
#include "lockfree.h"
#include "litmus.c"

static struct spsc q;
#define COUNT 5000000L
static void *produce(void *a) { (void)a; for (long i = 1; i <= COUNT; i++) while (!spsc_push(&q, i)) {} return NULL; }

#define NODES 4096
static struct lf_stack st;
static void *churn(void *a)
{
    (void)a;
    for (int k = 0; k < 200000; k++) {
        uint32_t i = lf_pop(&st);
        if (i == NIL) continue;
        st.pool[i].value++;                              /* we own this node exclusively until we push it back */
        lf_push(&st, i);
    }
    return NULL;
}

static struct seqpair sp;
static atomic_int stop_writer;
static void *writer(void *a)
{
    (void)a;
    for (long v = 1; !atomic_load(&stop_writer); v++) seq_write(&sp, v, 2 * v);   /* invariant: b == 2a */
    return NULL;
}

int main(void)
{
    /* SPSC */
    pthread_t p;
    pthread_create(&p, NULL, produce, NULL);
    long expect = 1, bad = 0, v;
    while (expect <= COUNT) if (spsc_pop(&q, &v)) { if (v != expect) bad++; expect++; }
    pthread_join(p, NULL);
    CHECK_EQ_INT(bad, 0);

    /* Treiber stack */
    st.pool = calloc(NODES, sizeof *st.pool);
    atomic_store(&st.head, pack(0, NIL));
    for (uint32_t i = 0; i < NODES; i++) lf_push(&st, i);
    uint32_t tag_before = tag_of(atomic_load(&st.head));
    pthread_t t[4];
    for (int i = 0; i < 4; i++) pthread_create(&t[i], NULL, churn, NULL);
    for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
    long total = 0;
    int count = 0;
    unsigned char *seen = calloc(NODES, 1);
    int dup = 0;
    for (uint32_t i; (i = lf_pop(&st)) != NIL;) { if (seen[i]++) dup++; count++; total += st.pool[i].value; }
    CHECK_EQ_INT(count, NODES);                          /* every node is back on the stack exactly once */
    CHECK_EQ_INT(dup, 0);
    CHECK(total > 0 && total <= 4L * 200000, "each successful pop/push pair incremented once (total %ld)", total);
    CHECK(tag_of(atomic_load(&st.head)) > tag_before, "the ABA tag advanced on every update");

    /* seqlock */
    pthread_t w;
    pthread_create(&w, NULL, writer, NULL);
    long torn = 0, a = 0, b = 0;
    for (int i = 0; i < 2000000; i++) { seq_read(&sp, &a, &b); if (b != 2 * a) torn++; }
    atomic_store(&stop_writer, 1);
    pthread_join(w, NULL);
    CHECK_EQ_INT(torn, 0);
    CHECK(a > 0, "the reader saw the writer's progress (a = %ld)", a);

    /* the memory model: sequential consistency restored by fences */
    int relaxed = run(0), fenced = run(1);
    printf("  SB litmus: both-zero %d times relaxed, %d times with seq_cst fences\n", relaxed, fenced);
    CHECK_EQ_INT(fenced, 0);
    return check_done();
}
