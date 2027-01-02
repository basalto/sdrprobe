#include "tech/lte_measure.h"

#include <string.h>

int lte_measure_power(const struct lte_samples *block,
                      const struct lte_samples *left,
                      const struct lte_cell *cell, int shared,
                      struct lte_reference_power *out) {
    const struct lte_samples *in = left ? left : block;
    struct lte_reference_power whole;
    float own;

    if (!lte_reference_power(in->i, in->q, in->count, in->rate, in->full_scale,
                             cell, out))
        return 0;
    /* The carrier's own power is the whole block's, whatever was taken out. */
    if (left && lte_reference_power(block->i, block->q, block->count,
                                    block->rate, block->full_scale, cell,
                                    &whole)) {
        out->rsrq_db += out->rssi_dbfs - whole.rssi_dbfs;
        out->rssi_dbfs = whole.rssi_dbfs;
    }
    /* There the power is that of both cells, and once the other is taken out
       some of this one is gone too. Its own does not depend on which of them
       the search named. */
    if (shared && lte_own_reference_power(block->i, block->q, block->count,
                                          block->rate, block->full_scale, cell,
                                          &own)) {
        out->rsrq_db += own - out->rsrp_dbfs;
        out->sinr_db += own - out->rsrp_dbfs;
        out->rsrp_dbfs = own;
    }
    return 1;
}

void lte_measure_cell(const struct lte_samples *block,
                      const struct lte_samples *left,
                      const struct lte_cell *cell, int shared,
                      struct lte_measured *out) {
    const struct lte_samples *in = left ? left : block;
    int p;

    memset(out, 0, sizeof(*out));
    out->power_valid = lte_measure_power(block, left, cell, shared,
                                         &out->power);
    out->ports_valid = lte_port_coherence(in->i, in->q, in->count, in->rate,
                                          cell, out->coherence);
    for (p = 0; out->ports_valid && p < LTE_PORT_COUNT; p++)
        out->port_count += out->coherence[p] >= LTE_PORT_COHERENCE_PRESENT;
    out->shape_valid = lte_channel_shape(in->i, in->q, in->count, in->rate,
                                         in->full_scale, cell, &out->shape);
}

void lte_measured_add(struct lte_cell_stats *stats,
                      const struct lte_cell *cell,
                      const struct lte_measured *measured) {
    lte_stats_for_cell(stats, cell->pci);
    lte_stat_add(&stats->frequency_khz,
                 (float)(cell->frequency_offset_hz / 1e3));
    lte_stat_add(&stats->pss, cell->pss_correlation);
    lte_stat_add(&stats->sss, cell->sss_correlation);
    if (measured->power_valid) {
        lte_stat_add(&stats->rsrp_dbfs, measured->power.rsrp_dbfs);
        lte_stat_add(&stats->rsrq_db, measured->power.rsrq_db);
        lte_stat_add(&stats->sinr_db, measured->power.sinr_db);
    }
    if (measured->shape_valid) {
        lte_stat_add(&stats->delay_ns, measured->shape.delay_ns);
        lte_stat_add(&stats->spread_ns, measured->shape.delay_spread_ns);
        lte_stat_add(&stats->drift_hz, measured->shape.drift_hz);
    }
    if (measured->ports_valid)
        lte_stat_add(&stats->ports, (float)measured->port_count);
}
