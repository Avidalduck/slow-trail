#pragma once
#include <math.h>

/* A district has two ascents. Each starts with a cleft at the toe, then
 * a second one above the ridge junction. The middle is deliberately full
 * of rock. The outer shoulders meet again above each tower. */
static inline float fracture_ease(float x) {
    return x < 0 ? 0 : x > 1 ? 1 : x * x * (3 - 2 * x);
}
static inline float fracture_crest(float z) {
    return remainderf(z - 1508, 3600);
}
static inline float fracture_fork(float crest) {
    float d = fabsf(crest);
    return 12 * fracture_ease((62 - fabsf(d - 1122)) / 49) +
           15 * fracture_ease((74 - fabsf(d - 745)) / 58);
}

/* Three broad seams cross the face between the gold pass and the
 * outer ridge. On the saddle the seam parts around a line of spires.
 * t is the horizontal fraction of the way toward the upper divide. */
static inline float fracture_cross(float t, int line) {
    float bow = fracture_ease(t * 4) * fracture_ease((1 - t) * 4);
    if (line == 1 || line == -1) return (line > 0 ? 22 : -15) * bow;
    return line < 0 ? -219 + 27 * bow : 219 - 20 * bow;
}
