/* kv.h — read "Key:   value kB" style fields from /proc files */
#ifndef KV_H
#define KV_H

#include <stdio.h>
#include <string.h>

static inline long kv_get(const char *path, const char *key)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[256];
    size_t k = strlen(key);
    long v = -1;
    while (fgets(line, sizeof line, f))
        if (strncmp(line, key, k) == 0 && line[k] == ':') { sscanf(line + k + 1, "%ld", &v); break; }
    fclose(f);
    return v;
}

static inline long read_long(const char *path)
{
    FILE *f = fopen(path, "r");
    long v = -1;
    if (f) { if (fscanf(f, "%ld", &v) != 1) v = -1; fclose(f); }
    return v;
}

#endif
