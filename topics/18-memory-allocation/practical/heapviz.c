/* heapviz — watch splitting, fragmentation and coalescing happen */
#include <stdio.h>
#include "mymalloc.h"

int main(void)
{
    my_init(4096);
    printf("fresh:                 "); my_dump();
    void *a = my_malloc(100), *b = my_malloc(200), *c = my_malloc(100), *d = my_malloc(300);
    printf("a,b,c,d allocated:     "); my_dump();
    my_free(b); my_free(d);
    printf("b,d freed (holes):     "); my_dump();
    printf("free %zu bytes, largest hole %zu: external fragmentation\n", my_free_bytes(), my_largest_free());
    my_free(c);
    printf("c freed (b+c+d merge): "); my_dump();
    my_free(a);
    printf("a freed (all merged):  "); my_dump();
    return 0;
}
