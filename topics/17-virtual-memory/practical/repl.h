#ifndef REPL_H
#define REPL_H

enum algo { FIFO, LRU, CLOCK, OPT, RANDOM };

/* Simulates `frames` physical frames serving the reference string; returns the number of page faults. */
int simulate(enum algo a, const int *refs, int n, int frames);

#endif
