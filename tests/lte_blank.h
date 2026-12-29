#ifndef LTE_BLANK_H
#define LTE_BLANK_H

#include "tech/lte_dsp.h"

/*
 * Take a cell's primary sequence out of a block, so that the search misses a
 * cell that is there: each one is written over with the traffic three slots
 * later. What a hold is for, on demand. Returns 0 if there was no cell.
 */
static int lte_blank_primary(float *i, float *q, size_t pairs) {
    struct lte_cell cell;
    size_t at, k;

    if (lte_cell_search(i, q, pairs, LTE_SAMPLE_RATE_HZ, &cell, NULL) != 1)
        return 0;
    at = (cell.subframe0_start + LTE_PSS_USEFUL_OFFSET) %
         LTE_HALF_FRAME_SAMPLES;
    for (; at + LTE_FFT_SIZE + 3 * LTE_SLOT_SAMPLES <= pairs;
         at += LTE_HALF_FRAME_SAMPLES)
        for (k = 0; k < LTE_FFT_SIZE; k++) {
            i[at + k] = i[at + k + 3 * LTE_SLOT_SAMPLES];
            q[at + k] = q[at + k + 3 * LTE_SLOT_SAMPLES];
        }
    return 1;
}

/* The blocks the suites do it to: four of `lte_b20_pci28.bin`'s thirty, and
   the first after the cell has had time to be believed. */
static int lte_blank_this(int block) { return block > 3 && block % 6 == 0; }

#endif
