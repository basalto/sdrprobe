#ifndef HERTZ_H
#define HERTZ_H

#include <inttypes.h>
#include <math.h>
#include <stdint.h>

/*
 * A frequency in whole hertz. In 32 bits one ends at 4295 MHz, and a receiver
 * here goes to 6000: past that it wraps, and tunes somewhere else with no error.
 * Every frequency held as a whole number has this type, so that one which does
 * not can be searched for. Sample rates are not frequencies here and stay in 32.
 */
typedef uint64_t hertz;

#define PRIhertz PRIu64

/* The highest that anything typed may name. No receiver goes near it. */
#define HERTZ_MAX 1000000000000ULL

/* The whole hertz nearest, and 0, which is no frequency, for none. */
static inline hertz hertz_of(double hz) {
    return hz > 0.0 && hz <= (double)HERTZ_MAX ? (hertz)llround(hz) : 0;
}

#endif
