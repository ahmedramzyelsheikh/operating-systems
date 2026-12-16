/* maps.h — find which /proc/self/maps line contains an address */
#ifndef MAPS_H
#define MAPS_H

#include <stdio.h>
#include <string.h>

struct mapping { unsigned long start, end; char perms[5]; char name[256]; };

/* Returns 1 and fills *m if addr is inside a mapping of this process. */
static inline int find_mapping(const void *addr, struct mapping *m)
{
    FILE *f = fopen("/proc/self/maps", "r");
    if (!f) return 0;
    char line[512];
    unsigned long a = (unsigned long)addr;
    int found = 0;
    while (!found && fgets(line, sizeof line, f)) {
        unsigned long s, e;
        char perms[5] = "", name[256] = "";
        /* 55d0c8a00000-55d0c8a01000 r-xp 00001000 08:01 1234   /path/to/prog */
        if (sscanf(line, "%lx-%lx %4s %*s %*s %*s %255[^\n]", &s, &e, perms, name) < 3) continue;
        if (a >= s && a < e) {
            m->start = s; m->end = e;
            memcpy(m->perms, perms, sizeof m->perms);
            char *n = name;
            while (*n == ' ') n++;
            snprintf(m->name, sizeof m->name, "%s", n);
            found = 1;
        }
    }
    fclose(f);
    return found;
}

#endif
