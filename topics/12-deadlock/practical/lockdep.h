/*
 * lockdep.h — a miniature of the Linux kernel's lock validator.
 *
 * Every time a thread acquires lock L while holding H, we record the edge H → L ("H is taken before L").
 * If adding an edge creates a cycle in this graph, some interleaving of the observed code paths can deadlock,
 * even if this particular run didn't. The deadlock is reported the FIRST time the bad order is seen.
 */
#ifndef LOCKDEP_H
#define LOCKDEP_H

#include <pthread.h>
#include <stdio.h>
#include <string.h>

#define LD_MAX 32

static pthread_mutex_t ld_graph_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned char ld_edge[LD_MAX][LD_MAX];
static int ld_reports;
static char ld_last_report[128];
static __thread int ld_held[LD_MAX], ld_nheld;

struct ld_mutex { pthread_mutex_t m; int id; const char *name; };
static const char *ld_names[LD_MAX];

static inline void ld_init(struct ld_mutex *l, int id, const char *name)
{
    pthread_mutex_init(&l->m, NULL);
    l->id = id; l->name = name; ld_names[id] = name;
}

static int ld_reaches(int from, int to, unsigned char *seen)
{
    if (from == to) return 1;
    seen[from] = 1;
    for (int k = 0; k < LD_MAX; k++)
        if (ld_edge[from][k] && !seen[k] && ld_reaches(k, to, seen)) return 1;
    return 0;
}

static inline void ld_lock(struct ld_mutex *l)
{
    pthread_mutex_lock(&ld_graph_lock);
    for (int i = 0; i < ld_nheld; i++) {
        int h = ld_held[i];
        if (ld_edge[h][l->id]) continue;
        unsigned char seen[LD_MAX] = {0};
        if (ld_reaches(l->id, h, seen)) {        /* L already (transitively) comes before H: H → L closes a cycle */
            ld_reports++;
            snprintf(ld_last_report, sizeof ld_last_report,
                     "possible deadlock: %s taken while holding %s, but %s → … → %s was seen before",
                     l->name, ld_names[h], l->name, ld_names[h]);
            fprintf(stderr, "  lockdep: %s\n", ld_last_report);
        }
        ld_edge[h][l->id] = 1;
    }
    pthread_mutex_unlock(&ld_graph_lock);
    pthread_mutex_lock(&l->m);
    ld_held[ld_nheld++] = l->id;
}

static inline void ld_unlock(struct ld_mutex *l)
{
    pthread_mutex_unlock(&l->m);
    for (int i = 0; i < ld_nheld; i++)
        if (ld_held[i] == l->id) { ld_held[i] = ld_held[--ld_nheld]; break; }
}

#endif
