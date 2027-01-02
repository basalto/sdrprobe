#ifndef WIFI_DSSS_H
#define WIFI_DSSS_H

#include <stddef.h>
#include <stdint.h>

#include "tech/wifi_phy.h"

/*
 * 802.11b: one frame from samples to octets, at 20 MS/s (802.11-2020 clauses
 * 15 and 16).
 *
 * A bit at 1 Mb/s is an eleven-chip code sent one way up or the other, once a
 * microsecond, which is 20 samples exactly. The chips are not whole samples:
 * there are 1.818 to each, so at 5.5 and 11 Mb/s, where the code is eight
 * chips and carries the data, they are taken between samples.
 *
 * The header has a 16-bit check of its own, so a length is believed here where
 * 802.11a/g's is not. Most networks at 2.4 GHz send their beacons this way.
 */

/* The quiet-air half: one of these for every 160 samples, each over the eight
   microseconds from there. */
#define WIFI_CODE_PAIRS 160
#define WIFI_CODE_BITS 8
#define WIFI_CODE_SPAN (20 * WIFI_CODE_BITS + 20)
struct wifi_code {
    float share;             /* of the energy that is in the code, 0 to 1 */
    int phase;               /* where in the 20 samples it begins */
};

/* `count` of them from `i`, `q`, which need WIFI_CODE_SPAN samples from the
   start of the last. */
void wifi_dsss_codes(const float *i, const float *q, size_t count,
                     struct wifi_code *out);

/* Whether the code is being sent here at all. */
int wifi_dsss_opens(const struct wifi_code *code);

/*
 * Read the frame whose preamble is under way at `from`, which is a code's place
 * plus its phase, out of `count` samples. When nothing starts here,
 * `out->end` is how far that was looked into.
 */
enum wifi_phy_result wifi_dsss_read(const float *i, const float *q,
                                    size_t count, size_t from,
                                    struct wifi_phy_frame *out);

#endif
