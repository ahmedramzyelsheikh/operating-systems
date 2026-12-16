/* journal.c — the crash model and three update protocols */
#include <stdio.h>
#include <string.h>
#include "journal.h"

static unsigned hash(const char *s) { unsigned h = 2166136261u; while (*s) h = (h ^ (unsigned char)*s++) * 16777619u; return h; }

static void setb(struct disk *d, int a, const char *s) { snprintf(d->b[a], BLEN, "%s", s); }

static void inode_text(char *out, int ptr, const char *content) { snprintf(out, BLEN, "ptr=%d sum=%u", ptr, hash(content)); }

void initial_disk(struct disk *d)
{
    memset(d, 0, sizeof *d);
    char ino[BLEN];
    inode_text(ino, 2, "hello");
    setb(d, INODE, ino);
    setb(d, BITMAP, "bits=1");                                  /* data block 2 (bit 0) in use */
    setb(d, 2, "hello");
    for (int j = JRNL; j < JRNL + 5; j++) setb(d, j, "free");
}

/* the three final ("home") writes */
static int home_writes(struct write *w)
{
    char ino[BLEN];
    inode_text(ino, 3, "world");
    w[0] = (struct write){ 3, "world", 0 };
    w[1] = (struct write){ BITMAP, "bits=2", 0 };               /* free block 2, mark block 3 */
    w[2] = (struct write){ INODE, "", 0 };
    snprintf(w[2].content, BLEN, "%s", ino);
    return 3;
}

int plan_update(enum mode m, struct write *w)
{
    struct write home[3];
    home_writes(home);
    if (m == IN_PLACE) { memcpy(w, home, sizeof home); return 3; }

    /* journal: TxBegin, three logged blocks "addr|content", TxEnd(commit), then checkpoint home writes, then free */
    int n = 0;
    w[n++] = (struct write){ JRNL, "TxB 1", 0 };
    unsigned sum = 0;
    for (int i = 0; i < 3; i++) {
        w[n] = (struct write){ JRNL + 1 + i, "", 0 };
        snprintf(w[n].content, BLEN, "%d|%s", home[i].addr, home[i].content);
        sum = sum * 31 + hash(w[n].content);
        n++;
    }
    if (m == JOURNAL_BARRIERS) w[n - 1].barrier_after = 1;      /* the log contents are durable BEFORE the commit */
    w[n] = (struct write){ JRNL + 4, "", 1 };                    /* commit block, then a barrier */
    if (m == JOURNAL_NO_BARRIER_CHECKSUM) snprintf(w[n].content, BLEN, "TxE 1 sum=%u", sum);
    else snprintf(w[n].content, BLEN, "TxE 1");
    n++;
    for (int i = 0; i < 3; i++) w[n++] = home[i];                /* checkpoint */
    w[n - 1].barrier_after = 1;
    w[n++] = (struct write){ JRNL, "free", 1 };                  /* the transaction is done: free the journal */
    return n;
}

void recover(struct disk *d, enum mode m)
{
    if (m == IN_PLACE) return;
    if (strcmp(d->b[JRNL], "TxB 1") != 0 || strncmp(d->b[JRNL + 4], "TxE 1", 5) != 0) return;   /* nothing committed */
    if (m == JOURNAL_NO_BARRIER_CHECKSUM) {                      /* only trust a commit whose checksum matches the log */
        unsigned sum = 0, want = 0;
        for (int i = 0; i < 3; i++) sum = sum * 31 + hash(d->b[JRNL + 1 + i]);
        if (sscanf(d->b[JRNL + 4], "TxE 1 sum=%u", &want) != 1 || want != sum) return;
    }
    for (int i = 0; i < 3; i++) {                                /* replay: idempotent, safe to repeat */
        int addr;
        char content[BLEN];
        if (sscanf(d->b[JRNL + 1 + i], "%d|%47[^\n]", &addr, content) == 2 && addr >= 0 && addr < JRNL) setb(d, addr, content);
        else return;                                             /* garbage in the log: a torn transaction */
    }
    setb(d, JRNL, "free");
}

enum outcome classify(const struct disk *d)
{
    int ptr;
    unsigned sum, bits;
    if (sscanf(d->b[INODE], "ptr=%d sum=%u", &ptr, &sum) != 2 || sscanf(d->b[BITMAP], "bits=%u", &bits) != 1) return INCONSISTENT;
    if (ptr < DATA0 || ptr >= JRNL) return INCONSISTENT;
    if (hash(d->b[ptr]) != sum) return INCONSISTENT;            /* the inode points at garbage */
    if (bits != 1u << (ptr - DATA0)) return INCONSISTENT;       /* leaked block, or an in-use block marked free */
    return ptr == 2 ? OLD : NEW;
}

void crash_everywhere(enum mode m, int counts[3])
{
    struct write w[16];
    int n = plan_update(m, w);
    counts[0] = counts[1] = counts[2] = 0;
    int start = 0;
    while (start <= n) {
        int end = start;                                         /* the group [start, end) ends at the next barrier */
        while (end < n && !w[end].barrier_after) end++;
        if (end < n) end++;
        int k = end - start;
        for (int mask = 0; mask < (1 << k); mask++) {            /* any subset of the in-flight group reached the disk */
            struct disk d;
            initial_disk(&d);
            for (int i = 0; i < start; i++) setb(&d, w[i].addr, w[i].content);   /* earlier groups: all durable */
            for (int i = 0; i < k; i++) if (mask & (1 << i)) setb(&d, w[start + i].addr, w[start + i].content);
            recover(&d, m);
            counts[classify(&d)]++;
        }
        if (start == n) break;
        start = end;
    }
}
