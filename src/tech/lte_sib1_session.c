#include "tech/lte_sib1_session.h"
#include "core/hertz.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void lte_sib1_session_reset(struct lte_sib1_session *s) {
    if (s)
        memset(s, 0, sizeof(*s));
}

int lte_sib1_session_on_carrier(const struct lte_sib1_session *s,
                                hertz frequency_hz) {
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

/* What was gathered of one cell's messages. */
static void forget_copies(struct lte_sib1_session *s) {
    memset(&s->combine, 0, sizeof(s->combine));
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

void lte_sib1_session_know(struct lte_sib1_session *s, hertz frequency_hz,
                           const struct lte_cell *cell,
                           const struct lte_mib *mib) {
    if (!s || !cell || !mib || cell->extended_cp || s->borrowed ||
        !lte_sib1_session_on_carrier(s, frequency_hz) ||
        s->count == LTE_SIB1_CELLS || place_of(s, cell->pci) < s->count)
        return;
    describe(&s->cells[s->count++], cell, mib);
}

void lte_sib1_session_observe(struct lte_sib1_session *s, hertz frequency_hz,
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
        forget_copies(s);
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
    forget_copies(s);
    s->cells[at] = found;
    s->current = at;
    s->have_current = 1;
}

static int being_read(const struct lte_sib1_session *s) {
    const struct lte_sib1_cell *c = lte_sib1_session_current(s);

    return c && lte_sib1_cell_open(c);
}

void lte_sib1_session_observe_all(struct lte_sib1_session *s,
                                  hertz frequency_hz,
                                  const struct lte_sib1_sighting *seen,
                                  int count) {
    int i;

    if (!s || !seen || count <= 0)
        return;
    /* Going by way of another cell would throw away the copies added up. */
    if (being_read(s) && lte_sib1_session_on_carrier(s, frequency_hz))
        for (i = 0; i < count; i++)
            if (seen[i].cell->pci == s->cells[s->current].cell.pci) {
                lte_sib1_session_observe(s, frequency_hz, seen[i].cell,
                                         seen[i].mib);
                return;
            }
    for (i = 0; i < count; i++) {
        lte_sib1_session_observe(s, frequency_hz, seen[i].cell, seen[i].mib);
        if (being_read(s))
            return;
    }
    if (count > 1)
        lte_sib1_session_observe(s, frequency_hz, seen[0].cell, seen[0].mib);
}

uint32_t lte_sib1_session_wants(struct lte_sib1_session *s,
                                uint32_t sample_rate_hz, uint32_t reach_hz) {
    struct lte_sib1_cell *c = current_cell(s);

    if (!c || s->borrowed || !lte_sib1_cell_open(c) ||
        sample_rate_hz >= c->rate_needed_hz)
        return 0;
    if (reach_hz < c->rate_needed_hz && c->outcome == LTE_SIB1_WAITING) {
        c->outcome = LTE_SIB1_OUT_OF_REACH;
        c->rate_reach_hz = reach_hz;
        return 0;
    }
    return c->rate_needed_hz;
}

void lte_sib1_session_borrowed(struct lte_sib1_session *s, double now) {
    int i;

    if (!s)
        return;
    s->borrowed = 1;
    forget_copies(s);
    /* The stream is counted in samples, which are now of another length. */
    for (i = 0; i < s->count; i++)
        s->cells[i].clock.set = 0;
    s->borrowed_at = now;
}

/* The time is up, or the receiver would not go on. */
static void stop_reading(struct lte_sib1_cell *c) {
    if (c->nr.offer_state == LTE_SI_READING)
        c->nr.offer_state = LTE_SI_MISSED;
    if (c->nr.list_state == LTE_SI_READING)
        c->nr.list_state = LTE_SI_MISSED;
}

void lte_sib1_session_refused(struct lte_sib1_session *s) {
    struct lte_sib1_cell *c = current_cell(s);

    if (c && c->outcome == LTE_SIB1_WAITING)
        c->outcome = LTE_SIB1_REFUSED;
    else if (c)
        stop_reading(c);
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

/* Which of the other two the cell sends, now that it has said. */
static void look_further(struct lte_sib1_cell *c) {
    const struct si_schedule *schedule = &c->message.schedule;

    c->nr.offer_state = schedule->read ? LTE_SI_READING : LTE_SI_UNLISTED;
    if (si_schedule_find(schedule, 24))
        c->nr.list_state = LTE_SI_READING;
    else
        c->nr.list_state = schedule->read && !schedule->more
                                ? LTE_SI_ABSENT : LTE_SI_UNLISTED;
}

/* Try a block for them, once the cell's timing is known. */
static void feed_further(struct lte_sib1_session *s, struct lte_sib1_cell *c,
                         const struct lte_sib1_samples *in,
                         const struct lte_sib1_others *others,
                         struct lte_sib1_work *work) {
    const struct si_schedule *schedule = &c->message.schedule;
    const struct si_block *at;
    uint8_t wanted[LTE_SI_SUBFRAMES] = { 0 };
    struct lte_si_found found;
    int i;

    if (c->nr.offer_state == LTE_SI_READING &&
        (at = si_schedule_find(schedule, 2)) != NULL)
        lte_si_windows(schedule, at->message, wanted);
    if (c->nr.list_state == LTE_SI_READING &&
        (at = si_schedule_find(schedule, 24)) != NULL)
        lte_si_windows(schedule, at->message, wanted);
    lte_si_find(in, &c->cell, others, s->frequency_offset_hz, &c->clock, wanted,
                work, &found);
    for (i = 0; i < found.count; i++) {
        struct lte_si_message said;

        if (!lte_si_parse(found.block[i].bits, found.block[i].bit_count,
                          &said))
            continue;
        if (said.has_sib2 && c->nr.offer_state == LTE_SI_READING) {
            c->nr.sib2 = said.sib2;
            c->nr.offer_state = LTE_SI_READ;
        }
        if (said.has_sib24 && c->nr.list_state == LTE_SI_READING) {
            c->nr.sib24 = said.sib24;
            c->nr.list_state = LTE_SI_READ;
        }
    }
}

int lte_sib1_session_feed(struct lte_sib1_session *s,
                          const struct lte_sib1_samples *in, double now,
                          struct lte_sib1_work *work) {
    struct lte_sib1_cell *c = current_cell(s);
    struct lte_sib1_others others;
    struct lte_sib1_block block;
    int result, answered = 0;

    if (!c || !lte_sib1_cell_open(c))
        return 0;
    if (s->borrowed)
        c->seconds = now - s->borrowed_at;
    others_known(s, &others);
    if (c->clock.set)
        lte_si_clock_follow(&c->clock, in);
    if (c->outcome == LTE_SIB1_ANSWERED && c->clock.set) {
        if (!s->borrowed)
            c->seconds += (double)in->count / in->rate;
        feed_further(s, c, in, &others, work);
        if (c->seconds >= LTE_SIB1_LIMIT_SECONDS)
            stop_reading(c);
        return 0;
    }
    result = lte_sib1_find(in, &c->cell, &others, s->frequency_offset_hz, work,
                           &s->combine, &block);
    if (result >= 0) {
        if (!s->borrowed)
            c->seconds += (double)in->count / in->rate;
        if (c->outcome == LTE_SIB1_WAITING) {
            c->blocks_tried++;
            if (block.status == LTE_SIB1_BAD_PARITY)
                c->parity_failures++;
            if (result == 1 &&
                lte_sib1_parse(block.bits, block.bit_count, &c->message)) {
                c->outcome = LTE_SIB1_ANSWERED;
                c->copies = block.copies;
                look_further(c);
                answered = 1;
            }
        }
        if (result == 1 && lte_sib1_cell_open(c) &&
            lte_si_clock_set(&c->clock, in, &block))
            feed_further(s, c, in, &others, work);
    }
    if (c->seconds >= LTE_SIB1_LIMIT_SECONDS) {
        if (c->outcome == LTE_SIB1_WAITING)
            c->outcome = LTE_SIB1_TIMED_OUT;
        stop_reading(c);
    }
    return answered;
}

int lte_sib1_session_done(const struct lte_sib1_session *s) {
    const struct lte_sib1_cell *c = lte_sib1_session_current(s);

    return s && s->borrowed && (!c || !lte_sib1_cell_open(c));
}

int lte_sib1_session_overdue(struct lte_sib1_session *s, double now) {
    struct lte_sib1_cell *c = current_cell(s);

    if (!s || !s->borrowed ||
        now - s->borrowed_at < LTE_SIB1_LIMIT_SECONDS + LTE_SIB1_GRACE_SECONDS)
        return 0;
    if (c && lte_sib1_cell_open(c)) {
        c->seconds = now - s->borrowed_at;
        if (c->outcome == LTE_SIB1_WAITING)
            c->outcome = LTE_SIB1_TIMED_OUT;
        stop_reading(c);
    }
    s->borrowed_at = now - LTE_SIB1_LIMIT_SECONDS;
    return 1;
}

void lte_sib1_session_stop(struct lte_sib1_session *s) {
    struct lte_sib1_cell *c = current_cell(s);

    if (c)
        stop_reading(c);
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
    forget_copies(s);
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
        if (s->borrowed && lte_sib1_cell_open(c))
            snprintf(out, cap, "Reading what it says about 5G at %.2f MS/s; "
                     "the measurements are paused.", c->rate_needed_hz / 1e6);
        break;
    }
}
