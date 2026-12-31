#include "tech/nr_sib1_message.h"

#include <string.h>

#include "tech/packed_bits.h"

static int skip_additions(struct packed_bits *r) {
    packed_additions(r, 0, NULL);
    return !r->short_of;
}

/* The level needed to camp, which is four optional fields and one that is
   not. */
static int skip_selection(struct packed_bits *r) {
    int offset = (int)packed_take(r, 1), uplink = (int)packed_take(r, 1);
    int quality = (int)packed_take(r, 1);
    int quality_offset = (int)packed_take(r, 1);

    if (packed_take(r, 6) > 48)
        return 0;
    if (offset)
        packed_take(r, 3);
    if (uplink)
        packed_take(r, 6);
    if (quality)
        packed_take(r, 5);
    if (quality_offset)
        packed_take(r, 3);
    return 1;
}

/* One entry is a list of operators who share an area and an identity. */
static int take_entry(struct packed_bits *r, struct nr_sib1_message *out) {
    int extended = (int)packed_take(r, 1), has_area = (int)packed_take(r, 1);
    int has_ran_area = (int)packed_take(r, 1);
    int count = (int)packed_take(r, 4) + 1;
    int first = out->plmn_count, area, i;
    uint64_t identity;

    if (count > NR_PLMN_MAX - first)
        return 0;
    for (i = first; i < first + count; i++) {
        struct nr_plmn *plmn = &out->plmn[i];

        if (!packed_operator(r, i > 0 ? plmn[-1].mcc : NULL, plmn->mcc,
                             plmn->mnc))
            return 0;
    }
    area = has_area ? (int)packed_take(r, 24) : -1;
    if (has_ran_area)
        packed_take(r, 8);
    identity = packed_take(r, 36);
    out->plmn_count = first + count;
    for (i = first; i < out->plmn_count; i++) {
        out->plmn[i].tracking_area = area;
        out->plmn[i].cell_identity = identity;
    }
    if (!packed_take(r, 1))
        for (i = first; i < out->plmn_count; i++)
            out->plmn[i].reserved = 1;
    return !extended || skip_additions(r);
}

/* Which other blocks there are and when. Returns 0 when what comes after it
   cannot be reached. */
static int take_schedule(struct packed_bits *r, struct si_schedule *s) {
    int extended = (int)packed_take(r, 1), request = (int)packed_take(r, 2);
    int has_area = (int)packed_take(r, 1), count = (int)packed_take(r, 5) + 1;
    int n, window;

    s->messages = count;
    for (n = 1; n <= count; n++) {
        int on_demand = (int)packed_take(r, 1), k = (int)packed_take(r, 3);
        int blocks;

        if (k > 6)
            break;
        for (blocks = (int)packed_take(r, 5) + 1; blocks; blocks--) {
            int tagged = (int)packed_take(r, 1), type;

            packed_take(r, 1);
            if (packed_take(r, 1)) {
                packed_take(r, 7);            /* a type added since */
                type = 0;
            } else {
                type = (int)packed_take(r, 4) + 2;
            }
            si_schedule_add(s, type <= 14 ? type : 0, 0, n, 80 << k,
                            on_demand);
            if (tagged)
                packed_take(r, 5);
        }
    }
    window = (int)packed_take(r, 4);
    if (n <= count || window > 10 || r->short_of) {
        memset(s, 0, sizeof(*s));
        return 0;
    }
    s->window = 5 << window;
    s->read = 1;
    if (request)
        return 0;                  /* how to ask for one, which is long */
    if (has_area)
        packed_take(r, 24);
    return !extended || skip_additions(r);
}

static int take_band(struct packed_bits *r) {
    int band;

    packed_take(r, 5);            /* extensions, and what is after it */
    packed_take(r, 1);
    packed_take(r, 3);            /* how many bands, less one */
    band = (int)packed_take(r, 1);
    packed_take(r, 1);
    return band ? (int)packed_take(r, 10) + 1 : 0;
}

int nr_sib1_parse(const uint8_t *bits, int count, struct nr_sib1_message *out) {
    struct packed_bits r = { bits, count, 0, 0 };
    int has_selection, has_failure, has_schedule, has_serving, extended;
    int entries, goes_on, i;

    memset(out, 0, sizeof(*out));
    /* Which message this is. The first bit opens an extension nobody has
       defined; the second is 1 for this block and 0 for all the others. */
    if (packed_take(&r, 1) != 0 || packed_take(&r, 1) != 1)
        return 0;
    has_selection = (int)packed_take(&r, 1);
    has_failure = (int)packed_take(&r, 1);
    has_schedule = (int)packed_take(&r, 1);
    has_serving = (int)packed_take(&r, 1);
    packed_take(&r, 6);            /* what comes after the band */
    goes_on = (int)packed_take(&r, 1);
    if (has_selection && !skip_selection(&r))
        return 0;

    extended = (int)packed_take(&r, 1);
    packed_take(&r, 1);            /* closed to other uses: just a flag */
    entries = (int)packed_take(&r, 4) + 1;
    if (entries > NR_PLMN_MAX)
        return 0;
    for (i = 0; i < entries; i++)
        if (!take_entry(&r, out))
            return 0;
    if (r.short_of)
        return 0;

    /* The rest is for the band and the list of other blocks. */
    if (extended && !skip_additions(&r))
        return 1;
    if (has_failure) {
        int offset = (int)packed_take(&r, 1);

        packed_take(&r, offset ? 9 : 5);
    }
    if (!has_schedule)
        out->schedule.read = !r.short_of;
    else if (!take_schedule(&r, &out->schedule))
        has_serving = 0;
    /* SIB15 and later are listed in a part of their own, far behind. */
    out->schedule.more |= out->schedule.read && goes_on;
    if (!has_serving)
        return 1;
    out->band = take_band(&r);
    if (r.short_of)
        out->band = 0;
    return 1;
}
