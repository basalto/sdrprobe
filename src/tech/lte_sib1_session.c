#include "tech/lte_sib1_session.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void lte_sib1_session_reset(struct lte_sib1_session *s) {
    if (s)
        memset(s, 0, sizeof(*s));
}

int lte_sib1_session_on_carrier(const struct lte_sib1_session *s,
                                uint32_t frequency_hz) {
    /* Half LTE's 100 kHz raster. */
    return s && llabs((long long)frequency_hz - (long long)s->frequency_hz) <
                    50000;
}

static struct lte_sib1_cell *current_cell(struct lte_sib1_session *s) {
    return s && s->have_current ? &s->cells[s->current] : NULL;
}

const struct lte_sib1_cell *
lte_sib1_session_current(const struct lte_sib1_session *s) {
    return s && s->have_current ? &s->cells[s->current] : NULL;
}

static int same_config(const struct lte_control_config *a,
                       const struct lte_control_config *b) {
    return a->pci == b->pci && a->prb == b->prb && a->ports == b->ports &&
           a->phich_sixths == b->phich_sixths &&
           a->phich_extended == b->phich_extended;
}

static int place_of(const struct lte_sib1_session *s, int pci) {
    int at;

    for (at = 0; at < s->count && s->cells[at].cell.pci != pci; at++)
        ;
    return at;
}

const struct lte_sib1_cell *
lte_sib1_session_cell(const struct lte_sib1_session *s, int pci) {
    int at = s ? place_of(s, pci) : 0;

    return s && at < s->count ? &s->cells[at] : NULL;
}

static void describe(struct lte_sib1_cell *out, const struct lte_cell *cell,
                     const struct lte_mib *mib) {
    memset(out, 0, sizeof(*out));
    out->cell.pci = cell->pci;
    out->cell.prb = mib->bandwidth_prb;
    out->cell.ports = mib->antenna_ports;
    out->cell.phich_sixths = mib->phich_resource_sixths;
    out->cell.phich_extended = mib->phich_extended;
    out->rate_needed_hz =
        (uint32_t)(lte_rate_factor(out->cell.prb) * LTE_SAMPLE_RATE_HZ);
}

void lte_sib1_session_know(struct lte_sib1_session *s, uint32_t frequency_hz,
                           const struct lte_cell *cell,
                           const struct lte_mib *mib) {
    if (!s || !cell || !mib || cell->extended_cp || s->borrowed ||
        !lte_sib1_session_on_carrier(s, frequency_hz) ||
        s->count == LTE_SIB1_CELLS || place_of(s, cell->pci) < s->count)
        return;
    describe(&s->cells[s->count++], cell, mib);
}

void lte_sib1_session_observe(struct lte_sib1_session *s, uint32_t frequency_hz,
                              const struct lte_cell *cell,
                              const struct lte_mib *mib) {
    struct lte_sib1_cell found;
    int at;

    if (!s || !cell || s->borrowed)
        return;
    if (!lte_sib1_session_on_carrier(s, frequency_hz)) {
        lte_sib1_session_reset(s);
        s->frequency_hz = frequency_hz;
    }
    s->frequency_offset_hz = cell->frequency_offset_hz;
    s->extended_cp = cell->extended_cp;
    at = place_of(s, cell->pci);
    if (at >= s->count || !s->have_current || s->current != at)
        memset(&s->combine, 0, sizeof(s->combine));
    s->have_current = at < s->count;
    if (s->have_current)
        s->current = at;
    if (!mib || cell->extended_cp)
        return;

    describe(&found, cell, mib);
    if (s->have_current && same_config(&s->cells[at].cell, &found.cell))
        return;
    if (!s->have_current) {
        if (s->count == LTE_SIB1_CELLS) {
            memmove(&s->cells[0], &s->cells[1],
                    (LTE_SIB1_CELLS - 1) * sizeof(s->cells[0]));
            s->count--;
        }
        at = s->count++;
    }
    memset(&s->combine, 0, sizeof(s->combine));
    s->cells[at] = found;
    s->current = at;
    s->have_current = 1;
}

static int waiting(const struct lte_sib1_session *s) {
    const struct lte_sib1_cell *c = lte_sib1_session_current(s);

    return c && c->outcome == LTE_SIB1_WAITING;
}

void lte_sib1_session_observe_all(struct lte_sib1_session *s,
                                  uint32_t frequency_hz,
                                  const struct lte_sib1_sighting *seen,
                                  int count) {
    int i;

    if (!s || !seen || count <= 0)
        return;
    /* Going by way of another cell would throw away the copies added up. */
    if (waiting(s) && lte_sib1_session_on_carrier(s, frequency_hz))
        for (i = 0; i < count; i++)
            if (seen[i].cell->pci == s->cells[s->current].cell.pci) {
                lte_sib1_session_observe(s, frequency_hz, seen[i].cell,
                                         seen[i].mib);
                return;
            }
    for (i = 0; i < count; i++) {
        lte_sib1_session_observe(s, frequency_hz, seen[i].cell, seen[i].mib);
        if (waiting(s))
            return;
    }
    if (count > 1)
        lte_sib1_session_observe(s, frequency_hz, seen[0].cell, seen[0].mib);
}

uint32_t lte_sib1_session_wants(struct lte_sib1_session *s,
                                uint32_t sample_rate_hz, uint32_t reach_hz) {
    struct lte_sib1_cell *c = current_cell(s);

    if (!c || s->borrowed || c->outcome != LTE_SIB1_WAITING ||
        sample_rate_hz >= c->rate_needed_hz)
        return 0;
    if (reach_hz < c->rate_needed_hz) {
        c->outcome = LTE_SIB1_OUT_OF_REACH;
        c->rate_reach_hz = reach_hz;
        return 0;
    }
    return c->rate_needed_hz;
}

void lte_sib1_session_borrowed(struct lte_sib1_session *s, double now) {
    if (!s)
        return;
    s->borrowed = 1;
    memset(&s->combine, 0, sizeof(s->combine));
    s->borrowed_at = now;
}

void lte_sib1_session_refused(struct lte_sib1_session *s) {
    struct lte_sib1_cell *c = current_cell(s);

    if (c)
        c->outcome = LTE_SIB1_REFUSED;
}

/* Every cell known on the carrier but the one being read. */
static void others_known(const struct lte_sib1_session *s,
                         struct lte_sib1_others *out) {
    int i;

    out->count = 0;
    for (i = 0; i < s->count && out->count < LTE_SIB1_OTHERS; i++)
        if (i != s->current)
            out->cell[out->count++] = s->cells[i].cell;
}

int lte_sib1_session_feed(struct lte_sib1_session *s,
                          const struct lte_sib1_samples *in, double now,
                          struct lte_sib1_work *work) {
    struct lte_sib1_cell *c = current_cell(s);
    struct lte_sib1_others others;
    struct lte_sib1_block block;
    int result;

    if (!c || c->outcome != LTE_SIB1_WAITING)
        return 0;
    if (s->borrowed)
        c->seconds = now - s->borrowed_at;
    others_known(s, &others);
    result = lte_sib1_find(in, &c->cell, &others, s->frequency_offset_hz, work,
                           &s->combine, &block);
    if (result >= 0) {
        c->blocks_tried++;
        if (!s->borrowed)
            c->seconds += (double)in->count / in->rate;
        if (block.status == LTE_SIB1_BAD_PARITY)
            c->parity_failures++;
        if (result == 1 &&
            lte_sib1_parse(block.bits, block.bit_count, &c->message)) {
            c->outcome = LTE_SIB1_ANSWERED;
            c->copies = block.copies;
            return 1;
        }
    }
    if (c->seconds >= LTE_SIB1_LIMIT_SECONDS)
        c->outcome = LTE_SIB1_TIMED_OUT;
    return 0;
}

int lte_sib1_session_done(const struct lte_sib1_session *s) {
    const struct lte_sib1_cell *c = lte_sib1_session_current(s);

    return s && s->borrowed && (!c || c->outcome != LTE_SIB1_WAITING);
}

int lte_sib1_session_overdue(struct lte_sib1_session *s, double now) {
    struct lte_sib1_cell *c = current_cell(s);

    if (!s || !s->borrowed ||
        now - s->borrowed_at < LTE_SIB1_LIMIT_SECONDS + LTE_SIB1_GRACE_SECONDS)
        return 0;
    if (c && c->outcome == LTE_SIB1_WAITING) {
        c->seconds = now - s->borrowed_at;
        c->outcome = LTE_SIB1_TIMED_OUT;
    }
    s->borrowed_at = now - LTE_SIB1_LIMIT_SECONDS;
    return 1;
}

void lte_sib1_session_returned(struct lte_sib1_session *s) {
    if (s)
        s->borrowed = 0;
}

void lte_sib1_session_again(struct lte_sib1_session *s) {
    struct lte_sib1_cell *c = current_cell(s);
    struct lte_control_config config;
    uint32_t needed;

    if (!c)
        return;
    config = c->cell;
    needed = c->rate_needed_hz;
    memset(&s->combine, 0, sizeof(s->combine));
    memset(c, 0, sizeof(*c));
    c->cell = config;
    c->rate_needed_hz = needed;
}

const char *lte_sib1_outcome_name(enum lte_sib1_outcome outcome) {
    switch (outcome) {
    case LTE_SIB1_WAITING: return "waiting";
    case LTE_SIB1_ANSWERED: return "read";
    case LTE_SIB1_OUT_OF_REACH: return "out-of-reach";
    case LTE_SIB1_REFUSED: return "refused";
    case LTE_SIB1_TIMED_OUT: return "timed-out";
    }
    return "?";
}

void lte_sib1_session_status(const struct lte_sib1_session *s, char *out,
                             size_t cap) {
    const struct lte_sib1_cell *c = lte_sib1_session_current(s);

    if (!out || cap == 0)
        return;
    out[0] = '\0';
    if (!c) {
        if (s && s->extended_cp)
            snprintf(out, cap, "SIB1 is not read from a cell with the "
                     "extended cyclic prefix.");
        return;
    }
    switch (c->outcome) {
    case LTE_SIB1_WAITING:
        if (s->borrowed)
            snprintf(out, cap, "Reading SIB1 at %.2f MS/s; the measurements "
                     "are paused.", c->rate_needed_hz / 1e6);
        else
            snprintf(out, cap, "SIB1 has not been read yet.");
        break;
    case LTE_SIB1_OUT_OF_REACH:
        snprintf(out, cap, "SIB1 needs %.2f MS/s to hear this whole cell; "
                 "this source reaches %.2f.", c->rate_needed_hz / 1e6,
                 c->rate_reach_hz / 1e6);
        break;
    case LTE_SIB1_REFUSED:
        snprintf(out, cap, "The receiver would not move to %.2f MS/s to read "
                 "SIB1.", c->rate_needed_hz / 1e6);
        break;
    case LTE_SIB1_TIMED_OUT:
        snprintf(out, cap, "No SIB1 passed its CRC in %.1f s and %llu "
                 "blocks.", c->seconds, (unsigned long long)c->blocks_tried);
        break;
    case LTE_SIB1_ANSWERED:
        break;
    }
}
