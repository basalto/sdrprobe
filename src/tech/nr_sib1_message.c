#include "tech/nr_sib1_message.h"

#include <string.h>

#include "tech/packed_bits.h"

/* What an extended sequence carries past the fields known here: a count, a
   flag for each, and each with its length in bytes. */
static int skip_extensions(struct packed_bits *r) {
    int count, present = 0, i;

    if (packed_take(r, 1))
        return 0;                      /* more than 64 of them */
    count = (int)packed_take(r, 6) + 1;
    for (i = 0; i < count; i++)
        present += (int)packed_take(r, 1);
    for (i = 0; i < present; i++) {
        int bytes = (int)packed_take(r, 8);

        if (bytes & 0x80)
            return 0;
        packed_take(r, 8 * bytes);
    }
    return 1;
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
    return !extended || skip_extensions(r);
}

/* Which other blocks there are and when. Returns 0 for one this does not
   follow. */
static int skip_schedule(struct packed_bits *r) {
    int extended = (int)packed_take(r, 1), request = (int)packed_take(r, 2);
    int has_area = (int)packed_take(r, 1), count = (int)packed_take(r, 5) + 1;

    if (request)
        return 0;
    while (count--) {
        int blocks;

        packed_take(r, 1);
        if (packed_take(r, 3) > 6)
            return 0;
        for (blocks = (int)packed_take(r, 5) + 1; blocks; blocks--) {
            int tagged = (int)packed_take(r, 1);

            packed_take(r, 1);
            if (packed_take(r, 1))
                packed_take(r, 7);            /* a type added since */
            else
                packed_take(r, 4);
            if (tagged)
                packed_take(r, 5);
        }
    }
    if (packed_take(r, 4) > 10)
        return 0;
    if (has_area)
        packed_take(r, 24);
    return !extended || skip_extensions(r);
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
    int entries, i;

    memset(out, 0, sizeof(*out));
    /* Which message this is. The first bit opens an extension nobody has
       defined; the second is 1 for this block and 0 for all the others. */
    if (packed_take(&r, 1) != 0 || packed_take(&r, 1) != 1)
        return 0;
    has_selection = (int)packed_take(&r, 1);
    has_failure = (int)packed_take(&r, 1);
    has_schedule = (int)packed_take(&r, 1);
    has_serving = (int)packed_take(&r, 1);
    packed_take(&r, 7);            /* what comes after the band */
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

    /* The rest is only for the band. */
    if (extended && !skip_extensions(&r))
        return 1;
    if (has_failure) {
        int offset = (int)packed_take(&r, 1);

        packed_take(&r, offset ? 9 : 5);
    }
    if (!has_serving || (has_schedule && !skip_schedule(&r)))
        return 1;
    out->band = take_band(&r);
    if (r.short_of)
        out->band = 0;
    return 1;
}
