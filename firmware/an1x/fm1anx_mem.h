/* fm1anx: the C library the units use. The FM-1 firmware has no <string.h>: felucca-bsp's chip/libc.c gives
 * memset, memcpy and memcmp. Declared here with the compiler's own size_t, which matches the host's libc too.
 * plieuwski */
#ifndef FM1ANX_MEM_H
#define FM1ANX_MEM_H
#include <stddef.h>
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
int memcmp(const void *a, const void *b, size_t n);
#endif
