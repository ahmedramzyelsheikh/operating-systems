/*
 * repl.c — page replacement policies over a reference string.
 *  FIFO   evict the page that was loaded first
 *  LRU    evict the page unused for the longest time
 *  CLOCK  approximate LRU with one "referenced" bit per frame and a sweeping hand (second chance)
 *  OPT    Belady's optimal: evict the page whose next use is furthest in the future (needs the future)
 *  RANDOM evict a random frame (deterministic seed)
 */
#include <stdint.h>
#include "repl.h"

#define MAXF 4096

int simulate(enum algo a, const int *refs, int n, int frames)
{
    int page[MAXF], ref[MAXF];
    long stamp[MAXF];                      /* FIFO: load time; LRU: last use */
    int used = 0, hand = 0, faults = 0;
    uint64_t seed = 12345;

    for (int t = 0; t < n; t++) {
        int p = refs[t], hit = -1;
        for (int i = 0; i < used; i++) if (page[i] == p) { hit = i; break; }
        if (hit >= 0) {
            if (a == LRU) stamp[hit] = t;
            ref[hit] = 1;                  /* the hardware sets the accessed bit */
            continue;
        }
        faults++;
        int victim;
        if (used < frames) {
            victim = used++;
        } else if (a == FIFO || a == LRU) {
            victim = 0;
            for (int i = 1; i < used; i++) if (stamp[i] < stamp[victim]) victim = i;
        } else if (a == CLOCK) {
            while (ref[hand]) { ref[hand] = 0; hand = (hand + 1) % used; }   /* second chance */
            victim = hand;
            hand = (hand + 1) % used;
        } else if (a == OPT) {
            victim = 0;
            int best = -1;
            for (int i = 0; i < used; i++) {
                int next = n;              /* never used again = infinitely far */
                for (int k = t + 1; k < n; k++) if (refs[k] == page[i]) { next = k; break; }
                if (next > best) { best = next; victim = i; }
            }
        } else {
            seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
            victim = (int)(seed % (uint64_t)used);
        }
        page[victim] = p;
        stamp[victim] = t;
        ref[victim] = (a == CLOCK) ? 1 : 0;
    }
    return faults;
}
