#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Stable bit positions in logbook.bin. One item from each group can be worn. */
enum {
    FIRST_TRACKS,
    SHUTTERBUG,
    SECOND_HOME,
    ON_DUTY,
    DOUBLE_TAKE,
    CLEAN_RUN,
    LONG_HAUL,
    WAYFINDER,
    SALVAGE,
    ALL_TRADES,
    NATURALIST,
    FOLKLORE,
    LOCAL_TRACK,
    LOCAL_RIMS,
    LOCAL_STRIPE,
    AWARD_COUNT
};
enum {
    ALL_AWARDS = (1u << AWARD_COUNT) - 1,
    RIMS = (1u << LOCAL_RIMS) | (1u << SHUTTERBUG) | (1u << CLEAN_RUN) | (1u << ALL_TRADES),
    STRIPES = (1u << LOCAL_STRIPE) | (1u << SECOND_HOME) | (1u << LONG_HAUL) | (1u << NATURALIST),
    PAINTS = ALL_AWARDS & ~(RIMS | STRIPES)
};

static inline bool single_finish(unsigned bits) {
    return !(bits & (bits - 1));
}
static inline bool valid_rewards(unsigned earned, unsigned worn) {
    return !(earned & ~ALL_AWARDS) && !(worn & ~earned) && single_finish(worn & PAINTS) &&
           single_finish(worn & RIMS) && single_finish(worn & STRIPES);
}
static inline unsigned preview_reward(unsigned worn, unsigned bit) {
    unsigned group = bit & RIMS ? RIMS : bit & STRIPES ? STRIPES : PAINTS;
    return (worn & ~group) | bit;
}
static inline unsigned finish_rgb(unsigned bits) {
    static const unsigned colors[AWARD_COUNT] = {0x16755a, 0xe58947, 0xfff4d4, 0xc02730, 0x21c2cd,
                                                 0xc1e6ff, 0x212a32, 0x254abc, 0xffbc2c, 0xffc22c,
                                                 0xffae24, 0x251d35, 0x91455d, 0x6ee8dc, 0xf5a668};
    return bits & ALL_AWARDS ? colors[__builtin_ctz(bits & ALL_AWARDS)] : 0;
}
