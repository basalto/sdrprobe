#ifndef LTE_REMOVE_H
#define LTE_REMOVE_H

#include <stddef.h>

#include "tech/lte_dsp.h"
#include "tech/lte_mib.h"

/*
 * Taking a cell that has been read out of the samples, to see what is under it.
 *
 * Two cells on one carrier can send the same primary sequence at the same
 * instant and their reference signals on the same subcarriers. The weaker of
 * two like that is missed: at 2640 MHz the search named PCI 158 beside 59 in
 * none of 132 blocks. But once a cell's broadcast has been read, everything it
 * sends in the places a search looks is known, and how it arrived can be
 * measured. With 59 taken out, 158 was found and read in all 132.
 */

/*
 * Take `cell` out of the samples: its two synchronisation signals, and its
 * broadcast channel with the reference signals around it. `mib` is what its
 * broadcast said in the frame at `cell->subframe0_start`. The rest of what it
 * sends stays. Returns 0, or -1 for what cannot be done: another sample rate,
 * or an extended cyclic prefix.
 */
int lte_cell_remove(float *i_samples, float *q_samples, size_t pair_count,
                    double sample_rate, const struct lte_cell *cell,
                    const struct lte_mib *mib);

/* A cell of a block, and what its broadcast says when it reads. */
struct lte_cell_read {
    struct lte_cell cell;
    int read;
    struct lte_mib mib;
};

/* The first search's, and as many again from under them. */
#define LTE_CELLS_READ_MAX (2 * LTE_MAX_CELLS_PER_CARRIER)

/* Room for a copy of a block. Nothing in it survives a call. */
#define LTE_REMAINDER_PAIRS 131072
struct lte_remainder {
    float i[LTE_REMAINDER_PAIRS], q[LTE_REMAINDER_PAIRS];
};

/* Give a cell found in what is left its correlations as a share of the whole
   block, like those of the cells found in it. */
void lte_remainder_share(const struct lte_remainder *left,
                         const float *i_samples, const float *q_samples,
                         struct lte_cell *cell);

/*
 * Every cell a block holds, and whether each one's broadcast reads. With
 * `under`, those that read are then taken out and what is left is searched,
 * once: a cell found only there has to read to be reported, and its
 * correlations are given as a share of the whole block, like the others'. That
 * is a second search, and NULL does without it. Returns how many.
 */
int lte_cells_read(const float *i_samples, const float *q_samples,
                   size_t pair_count, double sample_rate, float full_scale,
                   struct lte_remainder *under,
                   struct lte_cell_read out[LTE_CELLS_READ_MAX]);

#endif
