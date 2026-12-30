#include "tech/nr_sib1_message.h"

#include <string.h>

/* Bits still to come. Running out is remembered rather than tested at every
   read: a zero comes back and the message is refused at the end. */
struct reader {
    const uint8_t *bits;
    int count, at, short_of;
};

static uint64_t take(struct reader *r, int count) {
    uint64_t value = 0;

    while (count--) {
        value <<= 1;
        if (r->at < r->count)
            value |= r->bits[r->at++] & 1u;
        else
            r->short_of = 1;
    }
    return value;
}

/* A digit is an integer from 0 to 9 in four bits, which can hold more. */
static int take_digits(struct reader *r, int count, char *out) {
    int i, good = 1;

    for (i = 0; i < count; i++) {
        int digit = (int)take(r, 4);

        if (digit > 9)
            good = 0;
        out[i] = (char)('0' + digit % 10);
    }
    out[count] = '\0';
    return good;
}

/* What an extended sequence carries past the fields known here: a count, a
   flag for each, and each with its length in bytes. */
static int skip_extensions(struct reader *r) {
    int count, present = 0, i;

    if (take(r, 1))
        return 0;                      /* more than 64 of them */
    count = (int)take(r, 6) + 1;
    for (i = 0; i < count; i++)
        present += (int)take(r, 1);
    for (i = 0; i < present; i++) {
        int bytes = (int)take(r, 8);

        if (bytes & 0x80)
            return 0;
        take(r, 8 * bytes);
    }
    return 1;
}

/* The level needed to camp, which is four optional fields and one that is
   not. */
static int skip_selection(struct reader *r) {
    int offset = (int)take(r, 1), uplink = (int)take(r, 1);
    int quality = (int)take(r, 1), quality_offset = (int)take(r, 1);

    if (take(r, 6) > 48)
        return 0;
    if (offset)
        take(r, 3);
    if (uplink)
        take(r, 6);
    if (quality)
        take(r, 5);
    if (quality_offset)
        take(r, 3);
    return 1;
}

/* One entry is a list of operators who share an area and an identity. */
static int take_entry(struct reader *r, struct nr_sib1_message *out) {
    int extended = (int)take(r, 1), has_area = (int)take(r, 1);
    int has_ran_area = (int)take(r, 1), count = (int)take(r, 4) + 1;
    int first = out->plmn_count, area, i;
    uint64_t identity;

    if (count > NR_PLMN_MAX - first)
        return 0;
    for (i = first; i < first + count; i++) {
        struct nr_plmn *plmn = &out->plmn[i];

        /* A country code left out is the one before it in this list, so the
           first may not leave it out. */
        if (take(r, 1)) {
            if (!take_digits(r, 3, plmn->mcc))
                return 0;
        } else if (i > first) {
            memcpy(plmn->mcc, plmn[-1].mcc, sizeof(plmn->mcc));
        } else {
            return 0;
        }
        if (!take_digits(r, take(r, 1) ? 3 : 2, plmn->mnc))
            return 0;
    }
    area = has_area ? (int)take(r, 24) : -1;
    if (has_ran_area)
        take(r, 8);
    identity = take(r, 36);
    out->plmn_count = first + count;
    for (i = first; i < out->plmn_count; i++) {
        out->plmn[i].tracking_area = area;
        out->plmn[i].cell_identity = identity;
    }
    if (!take(r, 1))
        for (i = first; i < out->plmn_count; i++)
            out->plmn[i].reserved = 1;
    return !extended || skip_extensions(r);
}

/* Which other blocks there are and when. Returns 0 for one this does not
   follow. */
static int skip_schedule(struct reader *r) {
    int extended = (int)take(r, 1), request = (int)take(r, 2);
    int has_area = (int)take(r, 1), count = (int)take(r, 5) + 1;

    if (request)
        return 0;
    while (count--) {
        int blocks;

        take(r, 1);
        if (take(r, 3) > 6)
            return 0;
        for (blocks = (int)take(r, 5) + 1; blocks; blocks--) {
            int tagged = (int)take(r, 1);

            take(r, 1);
            if (take(r, 1))
                take(r, 7);            /* a type added since */
            else
                take(r, 4);
            if (tagged)
                take(r, 5);
        }
    }
    if (take(r, 4) > 8)
        return 0;
    if (has_area)
        take(r, 24);
    return !extended || skip_extensions(r);
}

static int take_band(struct reader *r) {
    int band;

    take(r, 5);                        /* extensions, and what is after it */
    take(r, 1);
    take(r, 3);                        /* how many bands, less one */
    band = (int)take(r, 1);
    take(r, 1);
    return band ? (int)take(r, 10) + 1 : 0;
}

int nr_sib1_parse(const uint8_t *bits, int count, struct nr_sib1_message *out) {
    struct reader r = { bits, count, 0, 0 };
    int has_selection, has_failure, has_schedule, has_serving, extended;
    int entries, i;

    memset(out, 0, sizeof(*out));
    /* Which message this is. The first bit opens an extension nobody has
       defined; the second is 1 for this block and 0 for all the others. */
    if (take(&r, 1) != 0 || take(&r, 1) != 1)
        return 0;
    has_selection = (int)take(&r, 1);
    has_failure = (int)take(&r, 1);
    has_schedule = (int)take(&r, 1);
    has_serving = (int)take(&r, 1);
    take(&r, 7);                       /* what comes after the band */
    if (has_selection && !skip_selection(&r))
        return 0;

    extended = (int)take(&r, 1);
    take(&r, 1);                       /* closed to other uses: just a flag */
    entries = (int)take(&r, 4) + 1;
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
        int offset = (int)take(&r, 1);

        take(&r, offset ? 9 : 5);
    }
    if (!has_serving || (has_schedule && !skip_schedule(&r)))
        return 1;
    out->band = take_band(&r);
    if (r.short_of)
        out->band = 0;
    return 1;
}
