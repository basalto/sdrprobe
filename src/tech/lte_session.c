#include "tech/lte_session.h"

#include <stdio.h>
#include <string.h>

const int lte_session_port_hypotheses[LTE_SESSION_PORT_HYPOTHESES] = {1, 2, 4};

void lte_session_reset(struct lte_session *s) {
    if (s)
        memset(s, 0, sizeof(*s));
}

/* Every measurement of this block into the run's statistics. */
static void lte_session_accumulate(struct lte_session *s) {
    lte_stats_for_cell(&s->stats, s->cell.pci);
    lte_stat_add(&s->stats.frequency_khz,
                 (float)(s->cell.frequency_offset_hz / 1e3));
    lte_stat_add(&s->stats.pss, s->cell.pss_correlation);
    lte_stat_add(&s->stats.sss, s->cell.sss_correlation);
    if (s->power_valid) {
        lte_stat_add(&s->stats.rsrp_dbfs, s->power.rsrp_dbfs);
        lte_stat_add(&s->stats.rsrq_db, s->power.rsrq_db);
        lte_stat_add(&s->stats.sinr_db, s->power.sinr_db);
    }
    if (s->shape_valid) {
        lte_stat_add(&s->stats.delay_ns, s->shape.delay_ns);
        lte_stat_add(&s->stats.spread_ns, s->shape.delay_spread_ns);
        lte_stat_add(&s->stats.drift_hz, s->shape.drift_hz);
    }
    if (s->port_coherence_valid) {
        int ports = 0, p;
        for (p = 0; p < LTE_PORT_COUNT; p++)
            if (s->port_coherence[p] >= LTE_PORT_COHERENCE_PRESENT)
                ports++;
        lte_stat_add(&s->stats.ports, (float)ports);
    }
}

int lte_broadcast_read(const float *i_samples, const float *q_samples,
                       size_t pair_count, double sample_rate,
                       const struct lte_cell *cell, struct lte_mib *mib,
                       int *ports, struct lte_trace *trace) {
    float soft[LTE_MIB_COPIES_MAX][LTE_PBCH_SOFT_BITS];
    int h;

    if (!cell || !mib)
        return 0;
    for (h = 0; h < LTE_SESSION_PORT_HYPOTHESES; h++) {
        int hypothesis = lte_session_port_hypotheses[h];

        if (lte_pbch_soft_bits(i_samples, q_samples, pair_count, sample_rate,
                               cell, cell->subframe0_start, hypothesis,
                               soft[0], trace) == LTE_PBCH_SOFT_BITS &&
            lte_mib_decode(soft[0], cell->pci, mib)) {
            if (ports)
                *ports = hypothesis;
            return 1;
        }
    }
    for (h = 0; h < LTE_SESSION_PORT_HYPOTHESES; h++) {
        int hypothesis = lte_session_port_hypotheses[h];
        int have[LTE_MIB_COPIES_MAX];
        size_t start = cell->subframe0_start;
        int count = 0;

        while (count < LTE_MIB_COPIES_MAX &&
               start + LTE_SUBFRAME_SAMPLES <= pair_count) {
            have[count] =
                lte_pbch_soft_bits(i_samples, q_samples, pair_count,
                                   sample_rate, cell, start, hypothesis,
                                   soft[count], NULL) == LTE_PBCH_SOFT_BITS;
            count++;
            start += LTE_FRAME_SAMPLES;
        }
        if (!lte_mib_decode_copies(soft, have, count, cell->pci, mib))
            continue;
        /* The chart shows the combining that read, not the last one tried. */
        if (trace)
            lte_pbch_soft_bits(i_samples, q_samples, pair_count, sample_rate,
                               cell, cell->subframe0_start, hypothesis,
                               soft[0], trace);
        if (ports)
            *ports = hypothesis;
        return 1;
    }
    return 0;
}

int lte_session_feed(struct lte_session *s, const float *i_samples,
                     const float *q_samples, size_t pair_count,
                     double sample_rate, float full_scale,
                     const struct lte_place *place, double now,
                     struct lte_trace *trace, struct lte_session_event *out) {
    struct lte_session_event event;
    struct lte_cell cell;
    struct lte_mib mib;
    float soft[LTE_PBCH_SOFT_BITS];
    int ports = 0, found, read = 0;

    memset(&event, 0, sizeof(event));
    if (out)
        *out = event;
    if (!s || !i_samples || !q_samples)
        return 0;

    s->blocks_seen++;

    /* ADR-0014: the arithmetic is the 1.92 MS/s grid and nothing else will
       do. Saying so beats an empty screen. */
    if (sample_rate != LTE_SAMPLE_RATE_HZ) {
        snprintf(s->status, sizeof(s->status),
                 "Receiver is at %.3f MS/s; LTE's grid is 1.920.",
                 sample_rate / 1e6);
        event.off_grid = 1;
        if (out)
            *out = event;
        return 0;
    }
    /* The search needs a whole half-frame plus a symbol to be sure of holding
       one synchronisation signal, and a whole subframe after it. */
    if (pair_count < (size_t)(LTE_HALF_FRAME_SAMPLES + LTE_FFT_SIZE)) {
        snprintf(s->status, sizeof(s->status),
                 "Block holds %zu samples; a cell search needs %d.",
                 pair_count, LTE_HALF_FRAME_SAMPLES + LTE_FFT_SIZE);
        event.block_too_short = 1;
        if (out)
            *out = event;
        return 0;
    }

    lte_hold_begin(&s->hold, place);
    found = lte_cell_search(i_samples, q_samples, pair_count, sample_rate,
                            &cell, trace) == 1;
    if (found) {
        lte_hold_seen(&s->hold, place, &cell);
        read = lte_broadcast_read(i_samples, q_samples, pair_count,
                                  sample_rate, &cell, &mib, &ports, trace);
        if (!read)
            lte_hold_unread(&s->hold, cell.pci);
    }
    /* A search that names nothing, or an identity nobody has believed, gives
       way to a cell known to be on this carrier and measured in this block. */
    if (place && !read && !(found && lte_hold_believes(&s->hold, cell.pci))) {
        struct lte_hold_block block = { i_samples, q_samples, pair_count,
                                        sample_rate, *place };
        struct lte_cell held[LTE_SESSION_HELD_TRIES];
        int count = lte_hold_recall(&s->hold, &block, &cell, found, held,
                                    LTE_SESSION_HELD_TRIES);
        int h;

        /* The first that reads, and when none does the first. */
        for (h = 0; h < count && !read; h++) {
            read = lte_broadcast_read(i_samples, q_samples, pair_count,
                                      sample_rate, &held[h], &mib, &ports,
                                      NULL);
            if (!read)
                lte_hold_unread(&s->hold, held[h].pci);
        }
        if (count > 0) {
            cell = held[read ? h - 1 : 0];
            found = 1;
            event.cell_held = 1;
            s->cells_held++;
            /* The charts are of the cell reported, and what the search left in
               them is not. */
            if (trace) {
                struct lte_cell again;

                lte_cell_measure_at(i_samples, q_samples, pair_count,
                                    sample_rate, &cell, cell.subframe0_start,
                                    0, &again, trace);
                if (read)
                    lte_pbch_soft_bits(i_samples, q_samples, pair_count,
                                       sample_rate, &cell,
                                       cell.subframe0_start, ports, soft,
                                       trace);
            }
        }
    }
    if (!found) {
        /*
         * The search fills in what it measured even when it refuses, and the
         * two cases are worth telling apart: an empty channel, or a carrier
         * whose primary sequence locked and whose secondary one did not.
         */
        if (cell.pss_correlation > 0.5f)
            snprintf(s->status, sizeof(s->status),
                     "A primary sequence at %.2f, but the secondary one only "
                     "reached %.2f against %.2f -- no identity.",
                     (double)cell.pss_correlation,
                     (double)cell.sss_correlation,
                     (double)cell.sss_runner_up);
        else
            snprintf(s->status, sizeof(s->status),
                     "No synchronisation signal here. Scan the band to find "
                     "one.");
        if (out)
            *out = event;
        return 0;
    }

    s->cell = cell;
    s->cell_valid = 1;
    s->cell_time = now;
    s->cells_found++;
    event.cell_found = 1;

    s->power_valid = lte_reference_power(i_samples, q_samples, pair_count,
                                         sample_rate, full_scale, &cell,
                                         &s->power);
    s->port_coherence_valid = lte_port_coherence(i_samples, q_samples,
                                                 pair_count, sample_rate,
                                                 &cell, s->port_coherence);
    s->shape_valid = lte_channel_shape(i_samples, q_samples, pair_count,
                                       sample_rate, full_scale, &cell,
                                       &s->shape);
    lte_session_accumulate(s);

    snprintf(s->status, sizeof(s->status),
             "Cell %d found; its broadcast has not decoded yet.", cell.pci);

    if (read) {
        /*
         * The mask is not required to agree with the combining, and requiring
         * it was a mistake that threw away every real message this decoder
         * produced. On the band 20 captures the message comes out under the
         * single-port combining and its mask says two ports -- consistently,
         * in every block, with a frame number advancing at exactly the right
         * rate. What guards against a lucky parity is the repeat below.
         */
        s->mibs_decoded++;
        event.parity_passed = 1;

        if (!lte_hold_read(&s->hold, place, &cell, &mib)) {
            snprintf(s->status, sizeof(s->status),
                     "A broadcast passed its parity; waiting for a second "
                     "that agrees with it.");
            if (out)
                *out = event;
            return 1;
        }

        s->mib = mib;
        s->mib_valid = 1;
        s->mib_pci = cell.pci;
        s->mib_time = now;
        s->mib_ports_used = ports;
        s->mibs_confirmed++;
        s->status[0] = '\0';
        event.message_confirmed = 1;
        if (out)
            *out = event;
        return 1;
    }

    if (out)
        *out = event;
    return 1;
}
