#ifndef LTE_MEASURE_H
#define LTE_MEASURE_H

#include <stddef.h>

#include "tech/lte_dsp.h"
#include "tech/lte_stats.h"

/*
 * What one cell measures to in one block, for the LTE view and for the chain
 * walk. They choose their cells differently; what is measured of one is the
 * same.
 */

/* A block of centred I/Q on the 1.92 MS/s grid. `full_scale` is the
   converter's, for the dBFS readings. */
struct lte_samples {
    const float *i, *q;
    size_t count;
    double rate;
    float full_scale;
};

struct lte_measured {
    /* 36.214's, in dBFS rather than dBm: see struct lte_reference_power. */
    int power_valid;
    struct lte_reference_power power;
    int ports_valid;
    float coherence[LTE_PORT_COUNT];
    int port_count;             /* of those, the ones transmitting */
    int shape_valid;
    struct lte_channel_shape shape;
};

/* Whether two cells send the references of their first antennas on the same
   elements. Those of the first two are three subcarriers apart. */
static inline int lte_shares_references(int pci, int other_pci) {
    return pci != other_pci && pci % 3 == other_pci % 3;
}

/*
 * Measure `cell`, which was found in `block` or, with `left` not NULL, in a
 * copy of it that another cell has been taken out of. `shared` is whether a
 * cell known to be on this carrier passes lte_shares_references() with it.
 */
void lte_measure_cell(const struct lte_samples *block,
                      const struct lte_samples *left,
                      const struct lte_cell *cell, int shared,
                      struct lte_measured *out);

/* Its power alone. Returns `power_valid`'s value. */
int lte_measure_power(const struct lte_samples *block,
                      const struct lte_samples *left,
                      const struct lte_cell *cell, int shared,
                      struct lte_reference_power *out);

/* One block's readings into a run's, which starts over when the identity
   changes. */
void lte_measured_add(struct lte_cell_stats *stats,
                      const struct lte_cell *cell,
                      const struct lte_measured *measured);

#endif
