#ifndef LTE_HOLD_H
#define LTE_HOLD_H

#include <stddef.h>
#include <stdint.h>

#include "core/hertz.h"
#include "tech/lte_dsp.h"
#include "tech/lte_mib.h"

/*
 * What is known about a carrier's cells from one block to the next.
 *
 * The search starts from nothing in every block and takes its timing from one
 * half-frame of it. Where three cells share a frame boundary it named the
 * strongest in 15 blocks of 44, while that cell was plainly there in all of
 * them (.scratch/lte-operator-attribution/issues/03).
 *
 * A cell is recalled only while two things hold:
 *
 *  - **Its own broadcast has been read.** The synchronisation signals cannot
 *    settle that: on the same recording an identity whose broadcast never
 *    reads, 398, passes the test below in every block. One read holds a cell
 *    for a few blocks, so that it gets the chance of the second that makes it
 *    believed: at EARFCN 6200 the search named a cell once in 117 blocks.
 *  - **It is there in this block.** Its secondary sequence, over every
 *    half-frame at the place expected, has to beat all 167 others
 *    (lte_cell_measure_at). Nothing is reported from memory alone.
 */

/* Where a block sits in the stream. Counted in samples, not in time: a block
   the program was too slow for is still counted, and a clock is not good to
   half a microsecond. Where samples are missing `first_pair` jumps, by more
   than anything here looks for. */
struct lte_place {
    int known;
    uint64_t first_pair;
    hertz carrier_hz;
};

/* A block and its place. */
struct lte_hold_block {
    const float *i_samples;
    const float *q_samples;
    size_t pair_count;
    double sample_rate_hz;
    struct lte_place place;
};

/*
 * The rule for believing a broadcast message, one per identity.
 *
 * It is a **memory of the previous pass, not a counter**: a message is
 * believed when the one before it, from the same cell, agrees with it.
 */
struct lte_mib_repeat {
    struct lte_mib previous;
    int have_previous;
};

static inline void lte_mib_repeat_reset(struct lte_mib_repeat *r) {
    if (r)
        r->have_previous = 0;
}

/*
 * Offer a parity pass. Returns 1 when it agrees with the one before it about
 * what a cell does not change between frames -- its bandwidth, its
 * acknowledgement channel and its antenna count -- and 0 otherwise. The frame
 * number is left out of that comparison because it advances, which is what it
 * is for.
 */
static inline int lte_mib_repeat_observe(struct lte_mib_repeat *r,
                                         const struct lte_mib *mib) {
    int agrees;

    if (!r || !mib)
        return 0;
    agrees = r->have_previous && lte_mib_same_cell(&r->previous, mib);
    r->previous = *mib;
    r->have_previous = 1;
    return agrees;
}

#define LTE_HOLD_CELLS 8

/* How far the frame may have moved: a little for the estimate itself, and 50
   parts per million of the time since, which covers an uncorrected crystal.
   Past the limit, about half a second, the search has to find it again. */
#define LTE_HOLD_WINDOW 4
#define LTE_HOLD_DRIFT 50e-6
#define LTE_HOLD_WINDOW_MAX 48

/* Blocks a believed cell may be tried without reading before it has to be
   believed again. A weak one that reads one time in five gets there about once
   in a million. */
#define LTE_HOLD_UNREAD_BLOCKS 64
/* And one read only once. Chance passes a parity every couple of thousand
   blocks, and is given no longer than this for it. */
#define LTE_HOLD_TRIAL_BLOCKS 8

struct lte_held {
    struct lte_cell cell;
    struct lte_mib_repeat repeat;
    int believed;
    int unread;             /* tries since its broadcast last read */
    int placed;             /* `frame_at` means something */
    uint64_t frame_at;      /* the start of one of its frames, in the stream */
};

struct lte_hold {
    hertz carrier_hz;
    int count;
    struct lte_held cells[LTE_HOLD_CELLS];      /* oldest first */
};

void lte_hold_reset(struct lte_hold *h);

/* Whether two tunings are one carrier. A receiver reads one request back a
   hertz or two apart at two sample rates. Half LTE's 100 kHz raster is another
   carrier. */
static inline int lte_same_carrier(hertz a_hz, hertz b_hz) {
    long long apart = (long long)a_hz - (long long)b_hz;

    return apart > -50000 && apart < 50000;
}

/* A new block. Another carrier forgets everything. `place` may be NULL or not
   known, and then nothing is recalled. */
void lte_hold_begin(struct lte_hold *h, const struct lte_place *place);

/* The search found this cell in the block. */
void lte_hold_seen(struct lte_hold *h, const struct lte_place *place,
                   const struct lte_cell *cell);

/* The cell's broadcast passed its parity in the block. Returns 1 when that
   agrees with the last one from the same cell, so that it is believed. */
int lte_hold_read(struct lte_hold *h, const struct lte_place *place,
                  const struct lte_cell *cell, const struct lte_mib *mib);

/* Its broadcast was tried in the block and did not read. */
void lte_hold_unread(struct lte_hold *h, int pci);

int lte_hold_believes(const struct lte_hold *h, int pci);

/*
 * The cells whose broadcast has been read that are in this block and not among
 * the `known_count` already in `known`: the believed ones first, and then by
 * correlation. Returns how many of `max`.
 *
 * Whoever tries one of them says how it went, with lte_hold_read or
 * lte_hold_unread. One that is never tried keeps its chance.
 */
int lte_hold_recall(struct lte_hold *h, const struct lte_hold_block *block,
                    const struct lte_cell *known, int known_count,
                    struct lte_cell *out, int max);

/* One held cell, by its identity: 1 with `out` filled when it is in this block.
   As above, whoever tries it says how it went. */
int lte_hold_find(struct lte_hold *h, const struct lte_hold_block *block,
                  int pci, struct lte_cell *out);

#endif
