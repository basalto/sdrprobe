#include "tech/nr_scan_session.h"

#include <stdio.h>
#include <string.h>

void nr_scan_session_clear(struct nr_scan_session *s) {
    memset(s, 0, sizeof(*s));
}

void nr_scan_session_begin(struct nr_scan_session *s,
                           const struct nr_band *band, int only_gscn,
                           int receiver, int asks_sib1) {
    nr_scan_session_clear(s);
    s->band = band;
    s->only_gscn = s->gscn = only_gscn;
    s->asks_sib1 = asks_sib1;
    s->tunings = only_gscn  ? NR_SCAN_ONLY_LOOKS
                 : receiver ? nr_scan_tunings(band) : 1;
    s->phase = NR_SCAN_SWEEP;
}

static void finish(struct nr_scan_session *s) {
    nr_scan_settle(&s->list);
    s->phase = NR_SCAN_IDLE;
}

int nr_scan_session_next(struct nr_scan_session *s, double *centre_hz,
                         uint32_t *rate_hz) {
    if (!nr_scan_session_running(s))
        return 0;
    *rate_hz = (uint32_t)nr_rate_hz(s->band->spacing_khz);
    if (s->phase == NR_SCAN_SWEEP) {
        if (s->tuning < s->tunings)
            s->centre_hz = s->only_gscn ? nr_gscn_hz(s->only_gscn)
                                        : nr_scan_centre_hz(s->band,
                                                            s->tuning);
        else
            s->phase = NR_SCAN_CONFIRM;
    }
    if (s->phase == NR_SCAN_CONFIRM) {
        s->gscn = nr_scan_next(&s->list);
        if (s->gscn < 0) {
            nr_scan_settle(&s->list);
            s->phase = NR_SCAN_WHOSE;
        }
    }
    if (s->phase == NR_SCAN_WHOSE) {
        *rate_hz = NR_WIDE_RATE_HZ;
        s->gscn = s->asks_sib1 ? nr_scan_next_sib1(&s->list) : -1;
        if (s->gscn < 0) {
            finish(s);
            return 0;
        }
    }
    if (s->phase != NR_SCAN_SWEEP)
        s->centre_hz = nr_gscn_hz(s->gscn);
    *centre_hz = s->centre_hz;
    return 1;
}

double nr_scan_session_due(const struct nr_scan_session *s, double now) {
    return s->phase == NR_SCAN_WHOSE
               ? nr_scan_sib1_due(&s->list, s->gscn, now) : now;
}

int nr_scan_search(const struct nr_scan_look *look, const double *references,
                   int reference_count, const struct nr_scan_list *list,
                   struct nr_cell cells[NR_WHOSE_CELLS_MAX]) {
    struct nr_known_cell known[NR_SCAN_MAX_FOUND];
    int k;

    for (k = 0; k < list->count; k++) {
        known[k].pci = list->found[k].cell.pci;
        known[k].reference_hz = nr_gscn_hz(list->found[k].gscn) -
                                look->tuned_hz;
    }
    return nr_cell_search_all(look->i, look->q,
                              nr_scan_look_pairs(look->spacing_khz),
                              look->spacing_khz, references, reference_count,
                              known, list->count, cells, NR_WHOSE_CELLS_MAX);
}

void nr_scan_session_look(struct nr_scan_session *s,
                          const struct nr_scan_look *look,
                          struct nr_scan_heard *out) {
    double references[NR_SCAN_PER_TUNING];
    int reference_count = 1;

    memset(out, 0, sizeof(*out));
    if (!nr_scan_session_running(s))
        return;
    if (s->phase == NR_SCAN_SWEEP && !s->only_gscn)
        reference_count = nr_scan_references(s->band, look->tuned_hz,
                                             references);
    else
        references[0] = nr_gscn_hz(s->gscn) - look->tuned_hz;
    out->count = nr_scan_search(look, references, reference_count, &s->list,
                                out->cells);
    if (s->phase == NR_SCAN_SWEEP) {
        nr_scan_take(&s->list, look->tuned_hz, out->cells, out->count);
        s->tuning++;
        s->looks++;
    } else if (s->phase == NR_SCAN_CONFIRM) {
        nr_scan_ask_again(&s->list, s->gscn, out->cells, out->count);
    }
    if (look->wide_i) {
        struct nr_whose_look wide = {
            .i = look->wide_i, .q = look->wide_q, .pairs = look->wide_pairs,
            .centre_hz = look->tuned_hz, .references = references,
            .reference_count = reference_count, .ended_at = look->ended_at
        };

        out->asked_count = nr_whose(&wide, out->cells, out->count, &s->list,
                                    out->asked);
    }
}

void nr_scan_session_give_up(struct nr_scan_session *s, const char *why) {
    if (!nr_scan_session_running(s))
        return;
    if (why && !s->problem[0])
        snprintf(s->problem, sizeof(s->problem), "%s", why);
    else if (!why && !s->looks && !s->problem[0])
        snprintf(s->problem, sizeof(s->problem),
                 "This capture is too short: a look takes %.0f ms unbroken.",
                 NR_SCAN_LOOK_SECONDS * 1e3);
    finish(s);
}

void nr_scan_session_stop(struct nr_scan_session *s) {
    if (!nr_scan_session_running(s))
        return;
    s->stopped = 1;
    finish(s);
}
