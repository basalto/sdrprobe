#include "tech/lte_sib1_message.h"

#include <stdio.h>
#include <string.h>

#include "tech/packed_bits.h"

/* A block added after the first release, by its place in the list of them. */
static void add_later(struct si_schedule *s, int index, int message,
                      int period_ms) {
    static const struct { int type; char letter; } later[] = {
        {19, 0}, {20, 0}, {21, 0}, {24, 0}, {25, 0}, {26, 0}, {26, 'a'},
        {27, 0}, {28, 0}, {29, 0}, {30, 0}, {31, 0}, {32, 0}, {33, 0}
    };
    int known = index < (int)(sizeof(later) / sizeof(later[0]));

    si_schedule_add(s, known ? later[index].type : 0,
                    known ? later[index].letter : 0, message, period_ms, 0);
}

/* How often a message comes, in ms: 8 to 512 frames. 0 for the value that has
   no meaning. */
static int take_period(struct packed_bits *r) {
    int k = (int)packed_take(r, 3);

    return k < 7 ? 80 << k : 0;
}

/* The later list's blocks, which have a table of their own. */
static void take_later_blocks(struct packed_bits *r, struct si_schedule *s,
                              int message, int period_ms) {
    int blocks = (int)packed_take(r, 5) + 1;

    while (blocks-- && !r->short_of) {
        int extended = (int)packed_take(r, 1);

        add_later(s, extended ? 14 : (int)packed_take(r, 4), message,
                  period_ms);
        if (extended)
            packed_take(r, 7);
    }
}

/* Passes over a cell's other bands' power limits, in either form. */
static void skip_power_limits(struct packed_bits *r, int bits) {
    int count = (int)packed_take(r, 3) + 1;

    while (count--) {
        int given = (int)packed_take(r, 1);

        if (bits)
            packed_take(r, (given ? 6 : 0) + bits);
        else if (given)
            packed_take(r, 8);
    }
}

/* One part of the chain below: the cell's own band's limits, then those of a
   list of other bands. */
static int skip_limits_part(struct packed_bits *r, int bits) {
    int own = (int)packed_take(r, 1), others = (int)packed_take(r, 1);
    int next = (int)packed_take(r, 1), count;

    if (own)
        skip_power_limits(r, bits);
    if (others)
        for (count = (int)packed_take(r, 3) + 1; count; count--)
            skip_power_limits(r, bits);
    return next;
}

/*
 * SIB19 and later may be in a second list, and SIB24 is, which is at the end of
 * a chain of parts added release by release (v8h0 to v12j0). Returns 0 when the
 * chain does not get that far.
 */
static int skip_to_later_list(struct packed_bits *r) {
    int own, others, next, count;

    others = (int)packed_take(r, 1);               /* v8h0: other bands */
    next = (int)packed_take(r, 1);
    if (others)
        packed_take(r, 6 * ((int)packed_take(r, 3) + 1));
    if (!next)
        return 0;
    own = (int)packed_take(r, 1);                  /* v9e0: bands past 64 */
    others = (int)packed_take(r, 1);
    next = (int)packed_take(r, 1);
    if (own)
        packed_take(r, 8);
    if (others)
        for (count = (int)packed_take(r, 3) + 1; count; count--)
            if (packed_take(r, 1))
                packed_take(r, 8);
    if (!next || !skip_limits_part(r, 5) ||        /* v10j0 */
        !skip_limits_part(r, 0))                   /* v10l0 */
        return 0;
    others = (int)packed_take(r, 1);               /* v10x0 */
    next = (int)packed_take(r, 1);
    if (others) {
        struct packed_bits passed;

        packed_open(r, &passed);
    }
    return next;
}

static void take_later_list(struct packed_bits *r, struct si_schedule *s,
                            const int *period_ms) {
    int more, added, n;

    if (!skip_to_later_list(r))
        return;
    more = (int)packed_take(r, 1);
    added = (int)packed_take(r, 1);
    packed_take(r, 1);
    if (more) {                                    /* to messages listed */
        int count = (int)packed_take(r, 5) + 1;

        for (n = 0; n < count; n++)
            if (packed_take(r, 1))
                take_later_blocks(r, s, n + 1,
                                  n < s->messages ? period_ms[n] : 0);
    }
    if (added) {                                   /* messages of their own */
        int count = (int)packed_take(r, 5) + 1;

        while (count-- && !r->short_of) {
            int period = take_period(r);

            take_later_blocks(r, s, ++s->messages, period);
        }
    }
}

/* What the cell sends besides this. The first message has System Information
   Block 2 in it and does not say so. */
static void take_schedule(struct packed_bits *r, int tdd, int goes_on,
                          struct si_schedule *s) {
    static const int windows[8] = { 1, 2, 5, 10, 15, 20, 40, 0 };
    int period_ms[32], count = (int)packed_take(r, 5) + 1, n, good = 1;

    s->messages = count;
    for (n = 0; n < count; n++) {
        int blocks;

        period_ms[n] = take_period(r);
        good &= period_ms[n] != 0;
        if (n == 0)
            si_schedule_add(s, 2, 0, 1, period_ms[0], 0);
        for (blocks = (int)packed_take(r, 5); blocks; blocks--) {
            if (packed_take(r, 1))
                add_later(s, (int)packed_take(r, 7), n + 1, period_ms[n]);
            else
                si_schedule_add(s, (int)packed_take(r, 4) + 3, 0, n + 1,
                                period_ms[n], 0);
        }
    }
    if (tdd)
        packed_take(r, 3 + 4);
    s->window = windows[packed_take(r, 3)];
    packed_take(r, 5);             /* goes up when any of it changes */
    if (r->short_of || !good || !s->window) {
        memset(s, 0, sizeof(*s));
        return;
    }
    s->read = 1;
    if (goes_on) {
        struct si_schedule longer = *s;
        struct packed_bits late;
        int has_late = (int)packed_take(r, 1);

        packed_take(r, 1);
        if (!has_late)
            return;
        packed_open(r, &late);
        if (!r->short_of)
            take_later_list(&late, &longer, period_ms);
        if (r->short_of || late.short_of)
            s->more = 1;
        else
            *s = longer;
    }
}

int lte_sib1_parse(const uint8_t *bits, int count,
                   struct lte_sib1_message *out) {
    struct packed_bits r = { bits, count, 0, 0 };
    int has_max_power, has_csg, tdd, goes_on, i;

    if (!bits || !out || count < 0)
        return 0;
    memset(out, 0, sizeof(*out));

    /* Which message this is. The first bit opens an extension nobody has
       defined; the second is 1 for this block and 0 for all the others. */
    if (packed_take(&r, 1) != 0 || packed_take(&r, 1) != 1)
        return 0;

    has_max_power = (int)packed_take(&r, 1);
    tdd = (int)packed_take(&r, 1);
    goes_on = (int)packed_take(&r, 1);
    has_csg = (int)packed_take(&r, 1);

    out->plmn_count = (int)packed_take(&r, 3) + 1;
    if (out->plmn_count > LTE_PLMN_MAX)
        return 0;
    for (i = 0; i < out->plmn_count; i++) {
        struct lte_plmn *plmn = &out->plmn[i];
        if (!packed_operator(&r, i > 0 ? plmn[-1].mcc : NULL, plmn->mcc,
                             plmn->mnc))
            return 0;
        plmn->reserved = packed_take(&r, 1) == 0;
    }

    out->tracking_area = (int)packed_take(&r, 16);
    out->cell_identity = (uint32_t)packed_take(&r, 28);
    out->barred = packed_take(&r, 1) == 0;
    packed_take(&r, 1);            /* reselection within the frequency */
    packed_take(&r, 1);            /* closed to all but a group */
    if (has_csg)
        packed_take(&r, 27);

    /* The level needed to camp: 49 values, and an offset from 1 to 8. */
    i = (int)packed_take(&r, 1);
    if (packed_take(&r, 6) > 48)
        return 0;
    if (i)
        packed_take(&r, 3);
    if (has_max_power)
        packed_take(&r, 6);
    out->band = (int)packed_take(&r, 6) + 1;
    if (r.short_of)
        return 0;
    take_schedule(&r, tdd, goes_on, &out->schedule);
    return 1;
}

void lte_sib1_operators(const struct lte_sib1_message *m, const char *before,
                        const char *between, char *out, size_t cap) {
    size_t used = 0;
    int n;

    if (cap)
        out[0] = '\0';
    for (n = 0; n < m->plmn_count && used < cap; n++)
        used += (size_t)snprintf(out + used, cap - used, "%s%s%s%s%s%s",
                                 n ? ", " : "", before, m->plmn[n].mcc,
                                 between, m->plmn[n].mnc,
                                 m->plmn[n].reserved ? " (reserved)" : "");
}
