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

/* A cell of this block, and what its broadcast gave. */
struct sighting {
    struct lte_cell cell;
    struct lte_mib mib;
    int found, held;
    int read, believed, ports;
};

/* The samples a cell is looked for in: the block, or a copy of it with the
   cell found first taken out. */
struct view_of {
    const float *i, *q;
    size_t count;
    double rate;
    float full_scale;
};

/* The cell on screen, and what was measured of it. */
static void forget_cell(struct lte_session *s) {
    s->cell_valid = s->mib_valid = s->have_over = 0;
    s->power_valid = s->port_coherence_valid = s->shape_valid = 0;
}

static void forget_carrier(struct lte_session *s, uint32_t carrier_hz) {
    forget_cell(s);
    s->carrier_hz = carrier_hz;
    s->carrier_count = 0;
    s->have_picked = 0;
    s->looked = 0;
}

void lte_session_pick(struct lte_session *s, uint32_t carrier_hz, int pci) {
    if (!s)
        return;
    if (!lte_same_carrier(s->carrier_hz, carrier_hz))
        forget_carrier(s, carrier_hz);
    s->have_picked = pci >= 0;
    s->picked_pci = pci;
    s->looked = 0;
    forget_cell(s);
    memset(&s->stats, 0, sizeof(s->stats));
    s->status[0] = '\0';
}

static void drop_listed(struct lte_session *s, int at) {
    memmove(&s->carrier[at], &s->carrier[at + 1],
            (size_t)(s->carrier_count - at - 1) * sizeof(s->carrier[0]));
    s->carrier_count--;
}

/* A believed cell in the list, which is kept by identity so that nothing in it
   changes places. */
static void list_cell(struct lte_session *s, const struct sighting *seen,
                      double now) {
    struct lte_carrier_cell *entry;
    int at, i, oldest = 0;

    for (at = 0; at < s->carrier_count &&
                 s->carrier[at].pci < seen->cell.pci; at++)
        ;
    if (at == s->carrier_count || s->carrier[at].pci != seen->cell.pci) {
        if (s->carrier_count == LTE_SESSION_CARRIER_CELLS) {
            for (i = 1; i < s->carrier_count; i++)
                if (s->carrier[i].read_at < s->carrier[oldest].read_at)
                    oldest = i;
            drop_listed(s, oldest);
            at -= oldest < at;
        }
        memmove(&s->carrier[at + 1], &s->carrier[at],
                (size_t)(s->carrier_count - at) * sizeof(s->carrier[0]));
        s->carrier_count++;
    }
    entry = &s->carrier[at];
    entry->pci = seen->cell.pci;
    entry->cell = seen->cell;
    entry->mib = seen->mib;
    entry->read_at = now;
}

static void read_broadcast(const struct view_of *view, struct sighting *seen,
                           struct lte_trace *trace) {
    seen->read = lte_broadcast_read(view->i, view->q, view->count, view->rate,
                                    &seen->cell, &seen->mib, &seen->ports,
                                    trace);
}

/* What became of a cell's broadcast. */
static void note(struct lte_session *s, const struct lte_place *place,
                 struct sighting *seen, double now) {
    if (!seen->read) {
        lte_hold_unread(&s->hold, seen->cell.pci);
        return;
    }
    seen->believed = lte_hold_read(&s->hold, place, &seen->cell, &seen->mib);
    if (seen->believed)
        list_cell(s, seen, now);
    else
        s->looked = 0;
}

/* The charts of a cell the search did not name. */
static void draw(const struct view_of *view, const struct sighting *seen,
                 struct lte_trace *trace) {
    float soft[LTE_PBCH_SOFT_BITS];
    struct lte_cell again;

    if (!trace)
        return;
    lte_cell_measure_at(view->i, view->q, view->count, view->rate, &seen->cell,
                        seen->cell.subframe0_start, 0, &again, trace);
    if (seen->read)
        lte_pbch_soft_bits(view->i, view->q, view->count, view->rate,
                           &seen->cell, seen->cell.subframe0_start,
                           seen->ports, soft, trace);
}

/* The cell of the block that is easiest to find: the search's, or one held. */
static struct sighting first_cell(struct lte_session *s,
                                  const struct view_of *view,
                                  const struct lte_place *place, double now,
                                  struct lte_trace *trace) {
    struct sighting seen;
    int read_already = 0;

    memset(&seen, 0, sizeof(seen));
    seen.found = lte_cell_search(view->i, view->q, view->count, view->rate,
                                 &seen.cell, trace) == 1;
    if (seen.found) {
        lte_hold_seen(&s->hold, place, &seen.cell);
        read_broadcast(view, &seen, trace);
        if (!seen.read)
            lte_hold_unread(&s->hold, seen.cell.pci);
        read_already = seen.read;
    }
    /* A search that names nothing, or an identity nobody has believed, gives
       way to a cell known to be on this carrier and measured in this block. */
    if (place && !seen.read &&
        !(seen.found && lte_hold_believes(&s->hold, seen.cell.pci))) {
        struct lte_hold_block block = { view->i, view->q, view->count,
                                        view->rate, *place };
        struct lte_cell held[LTE_SESSION_HELD_TRIES];
        int count = lte_hold_recall(&s->hold, &block, &seen.cell, seen.found,
                                    held, LTE_SESSION_HELD_TRIES);
        int h;

        /* The first that reads, and when none does the first. */
        for (h = 0; h < count && !read_already; h++) {
            struct sighting tried;

            memset(&tried, 0, sizeof(tried));
            tried.cell = held[h];
            tried.found = tried.held = 1;
            read_broadcast(view, &tried, NULL);
            if (!tried.read)
                lte_hold_unread(&s->hold, held[h].pci);
            read_already = tried.read;
            if (h == 0 || tried.read)
                seen = tried;
        }
        if (count > 0)
            draw(view, &seen, trace);
    }
    if (seen.read)
        note(s, place, &seen, now);
    return seen;
}

/*
 * The carrier's other cells, in what is left once the first is out: all of
 * them when a look is due, and otherwise the picked one alone where it has to
 * be. Returns the picked one, or with nothing found.
 */
static struct sighting other_cells(struct lte_session *s,
                                   const struct view_of *block,
                                   const struct view_of *left,
                                   const struct lte_place *place,
                                   const struct sighting *first, int due,
                                   struct lte_remainder *room, double now) {
    struct lte_cell cells[LTE_MAX_CELLS_PER_CARRIER];
    struct sighting picked;
    int count = 0, i;

    memset(&picked, 0, sizeof(picked));
    if (due) {
        s->looked = 1;
        s->pairs_since_look = 0;
        count = lte_cell_search_all(left->i, left->q, left->count, left->rate,
                                    left->full_scale, cells,
                                    LTE_MAX_CELLS_PER_CARRIER, NULL);
    }
    for (i = 0; i < count; i++) {
        struct sighting seen;

        if (cells[i].pci == first->cell.pci)
            continue;
        memset(&seen, 0, sizeof(seen));
        seen.cell = cells[i];
        seen.found = 1;
        read_broadcast(left, &seen, NULL);
        if (first->read)
            lte_remainder_share(room, block->i, block->q, &seen.cell);
        if (seen.read || !s->have_picked || seen.cell.pci != s->picked_pci)
            note(s, place, &seen, now);
        /* The picked one is tried again below when it does not read, and noted
           there. */
        if (s->have_picked && seen.cell.pci == s->picked_pci)
            picked = seen;
    }
    if (s->have_picked && !picked.read && s->picked_pci != first->cell.pci) {
        struct lte_hold_block where = { left->i, left->q, left->count,
                                        left->rate, { 0, 0, 0 } };
        struct sighting held;

        memset(&held, 0, sizeof(held));
        if (place)
            where.place = *place;
        held.held = held.found = place &&
            lte_hold_find(&s->hold, &where, s->picked_pci, &held.cell);
        if (held.found) {
            read_broadcast(left, &held, NULL);
            if (first->read)
                lte_remainder_share(room, block->i, block->q, &held.cell);
            picked = held;
        }
        if (picked.found)
            note(s, place, &picked, now);
    }
    return picked;
}

/* Whether another cell of the carrier sends references where the one shown does.
   Those of its first two antennas are three subcarriers apart. */
static int shares_references(const struct lte_session *s) {
    int i;

    for (i = 0; i < s->carrier_count; i++)
        if (s->carrier[i].pci != s->cell.pci &&
            s->carrier[i].pci % 3 == s->cell.pci % 3)
            return 1;
    return 0;
}

/* What the block's cell measures to. The carrier's own power is the whole
   block's, whatever was taken out of it. */
static void measure(struct lte_session *s, const struct view_of *block,
                    const struct view_of *view) {
    struct lte_reference_power whole;
    float own;

    s->power_valid = lte_reference_power(view->i, view->q, view->count,
                                         view->rate, view->full_scale,
                                         &s->cell, &s->power);
    if (s->power_valid && s->have_over &&
        lte_reference_power(block->i, block->q, block->count, block->rate,
                            block->full_scale, &s->cell, &whole)) {
        s->power.rsrq_db += s->power.rssi_dbfs - whole.rssi_dbfs;
        s->power.rssi_dbfs = whole.rssi_dbfs;
    }
    /* There the power is that of both cells, and once the other is taken out
       some of this one is gone too. Its own does not depend on which of them
       the search named. */
    if (s->power_valid && shares_references(s) &&
        lte_own_reference_power(block->i, block->q, block->count, block->rate,
                                block->full_scale, &s->cell, &own)) {
        s->power.rsrq_db += own - s->power.rsrp_dbfs;
        s->power.sinr_db += own - s->power.rsrp_dbfs;
        s->power.rsrp_dbfs = own;
    }
    s->port_coherence_valid = lte_port_coherence(view->i, view->q, view->count,
                                                 view->rate, &s->cell,
                                                 s->port_coherence);
    s->shape_valid = lte_channel_shape(view->i, view->q, view->count,
                                       view->rate, view->full_scale, &s->cell,
                                       &s->shape);
    lte_session_accumulate(s);
}

/* Why no cell is reported from this block. The search fills in what it
   measured even when it refuses. */
static void say_nothing_found(struct lte_session *s,
                              const struct sighting *first) {
    if (s->have_picked)
        snprintf(s->status, sizeof(s->status),
                 "Cell %d was not found in the last block.", s->picked_pci);
    else if (first->cell.pss_correlation > 0.5f)
        snprintf(s->status, sizeof(s->status),
                 "A primary sequence at %.2f, but the secondary one only "
                 "reached %.2f against %.2f -- no identity.",
                 (double)first->cell.pss_correlation,
                 (double)first->cell.sss_correlation,
                 (double)first->cell.sss_runner_up);
    else
        snprintf(s->status, sizeof(s->status),
                 "No synchronisation signal here. Scan the band to find "
                 "one.");
}

/* Whether the block can be searched, with the reason when not. */
static int can_search(struct lte_session *s, const struct view_of *block,
                      struct lte_session_event *event) {
    /* ADR-0014: the arithmetic is the 1.92 MS/s grid and nothing else will
       do. Saying so beats an empty screen. */
    if (block->rate != LTE_SAMPLE_RATE_HZ) {
        snprintf(s->status, sizeof(s->status),
                 "Receiver is at %.3f MS/s; LTE's grid is 1.920.",
                 block->rate / 1e6);
        event->off_grid = 1;
        return 0;
    }
    /* The search needs a whole half-frame plus a symbol to be sure of holding
       one synchronisation signal, and a whole subframe after it. */
    if (block->count < (size_t)(LTE_HALF_FRAME_SAMPLES + LTE_FFT_SIZE)) {
        snprintf(s->status, sizeof(s->status),
                 "Block holds %zu samples; a cell search needs %d.",
                 block->count, LTE_HALF_FRAME_SAMPLES + LTE_FFT_SIZE);
        event->block_too_short = 1;
        return 0;
    }
    return 1;
}

int lte_session_feed(struct lte_session *s, const float *i_samples,
                     const float *q_samples, size_t pair_count,
                     double sample_rate, float full_scale,
                     const struct lte_place *place, double now,
                     struct lte_remainder *room, struct lte_trace *trace,
                     struct lte_session_event *out) {
    struct view_of block = { i_samples, q_samples, pair_count, sample_rate,
                             full_scale };
    struct view_of left = block, *view = &block;
    struct lte_session_event none;
    struct sighting shown;
    int at, due, elsewhere;

    if (!out)
        out = &none;
    memset(out, 0, sizeof(*out));
    if (!s || !i_samples || !q_samples)
        return 0;

    s->blocks_seen++;
    if (!can_search(s, &block, out))
        return 0;

    if (place && !lte_same_carrier(s->carrier_hz, place->carrier_hz))
        forget_carrier(s, place->carrier_hz);
    for (at = s->carrier_count - 1; at >= 0; at--)
        if (now - s->carrier[at].read_at > LTE_SESSION_LISTED_SECONDS)
            drop_listed(s, at);
    lte_hold_begin(&s->hold, place);
    s->pairs_since_look += pair_count;

    shown = first_cell(s, &block, place, now, trace);
    elsewhere = s->have_picked &&
                !(shown.found && shown.cell.pci == s->picked_pci);
    due = room && shown.found &&
          (!s->looked || s->pairs_since_look >= LTE_SESSION_LOOK_PAIRS);
    if (room && pair_count <= LTE_REMAINDER_PAIRS && (due || elsewhere)) {
        struct sighting first = shown, picked;

        if (first.read) {
            memcpy(room->i, i_samples, pair_count * sizeof(room->i[0]));
            memcpy(room->q, q_samples, pair_count * sizeof(room->q[0]));
            if (lte_cell_remove(room->i, room->q, pair_count, sample_rate,
                                &first.cell, &first.mib) == 0) {
                left.i = room->i;
                left.q = room->q;
            } else {
                first.read = 0;
            }
        }
        picked = other_cells(s, &block, &left, place, &first, due, room, now);
        if (elsewhere && picked.found) {
            shown = picked;
            view = &left;
            elsewhere = 0;
            draw(view, &shown, trace);
        }
        s->over_pci = first.cell.pci;
    }
    if (!shown.found || elsewhere) {
        say_nothing_found(s, &shown);
        /* The charts would be another cell's. */
        if (elsewhere && trace)
            memset(trace, 0, sizeof(*trace));
        return 0;
    }

    s->cell = shown.cell;
    s->cell_valid = 1;
    s->cell_time = now;
    s->cells_found++;
    s->cells_held += (uint64_t)shown.held;
    s->have_over = view == &left && left.i != block.i;
    out->cell_found = 1;
    out->cell_held = shown.held;
    out->parity_passed = shown.read;
    out->message_confirmed = shown.believed;
    measure(s, &block, view);

    /*
     * The mask is not required to agree with the combining, and requiring it
     * was a mistake that threw away every real message this decoder produced.
     * On the band 20 captures the message comes out under the single-port
     * combining and its mask says two ports -- consistently, in every block,
     * with a frame number advancing at exactly the right rate. What guards
     * against a lucky parity is that a second one has to agree.
     */
    s->mibs_decoded += (uint64_t)shown.read;
    if (shown.believed) {
        s->mib = shown.mib;
        s->mib_valid = 1;
        s->mib_pci = shown.cell.pci;
        s->mib_time = now;
        s->mib_ports_used = shown.ports;
        s->mibs_confirmed++;
        s->status[0] = '\0';
    } else if (shown.read) {
        snprintf(s->status, sizeof(s->status),
                 "A broadcast passed its parity; waiting for a second that "
                 "agrees with it.");
    } else {
        snprintf(s->status, sizeof(s->status),
                 "Cell %d found; its broadcast has not decoded yet.",
                 shown.cell.pci);
    }
    return 1;
}
