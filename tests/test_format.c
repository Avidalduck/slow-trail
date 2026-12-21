#include "format.h"
#include <assert.h>
#include <limits.h>
#include <string.h>
#include <stdio.h>
#define MATCH(...)                                                                                      \
    do {                                                                                                \
        char a[128], b[128];                                                                            \
        for (size_t n = 0; n <= sizeof a; ++n) {                                                        \
            memset(a, 0x7a, sizeof a);                                                                  \
            memset(b, 0x7a, sizeof b);                                                                  \
            int len = snprintf(a, n, __VA_ARGS__);                                                      \
            assert(trail_format(b, n, __VA_ARGS__) == len);                                             \
            assert(!memcmp(a, b, sizeof a));                                                            \
        }                                                                                               \
    } while (0)
int main(void) {
    for (int i = 0; i <= 9999; i++)
        MATCH("%s/pic%02d.bmp", "sdmc:/3ds/slowtrail/world2", i);
    MATCH("%s.%08lx%s", "survey", 0x00a09bedul, ".bak");
    MATCH("%d %d %u %lu %c%02d %%", INT_MIN, INT_MAX, UINT_MAX, ULONG_MAX, 'N', 7);
    for (int i = -320; i <= 320; i++)
        MATCH("%+.0f %.1f %.2f", i * .125, i * .125, i * .125);
    MATCH("%.0f %.1f %.2f", -0., 1.e10, .007);
    puts("3DS labels, 10,000 photo names, survey paths and all buffer lengths passed");
}
