#include "tech/lte_sib1_message.h"

#include <stdio.h>
#include <string.h>

/* Bits still to come. Running out is remembered rather than tested at every
   read: a zero comes back and the message is refused at the end. */
struct reader {
    const uint8_t *bits;
    int count, at, short_of;
};

static uint32_t take(struct reader *r, int count) {
    uint32_t value = 0;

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
        uint32_t digit = take(r, 4);
        if (digit > 9)
            good = 0;
        out[i] = (char)('0' + digit % 10);
    }
    out[count] = '\0';
    return good;
}

int lte_sib1_parse(const uint8_t *bits, int count,
                   struct lte_sib1_message *out) {
    struct reader r = { bits, count, 0, 0 };
    int has_max_power, has_csg, i;

    if (!bits || !out || count < 0)
        return 0;
    memset(out, 0, sizeof(*out));

    /* Which message this is. The first bit opens an extension nobody has
       defined; the second is 1 for this block and 0 for all the others. */
    if (take(&r, 1) != 0 || take(&r, 1) != 1)
        return 0;

    has_max_power = (int)take(&r, 1);
    take(&r, 2);                        /* the TDD arrangement, extensions */
    has_csg = (int)take(&r, 1);

    out->plmn_count = (int)take(&r, 3) + 1;
    if (out->plmn_count > LTE_PLMN_MAX)
        return 0;
    for (i = 0; i < out->plmn_count; i++) {
        struct lte_plmn *plmn = &out->plmn[i];
        /* A country code left out is the one before it, so the first may
           not leave it out. */
        if (take(&r, 1)) {
            if (!take_digits(&r, 3, plmn->mcc))
                return 0;
        } else if (i > 0) {
            memcpy(plmn->mcc, out->plmn[i - 1].mcc, sizeof(plmn->mcc));
        } else {
            return 0;
        }
        if (!take_digits(&r, take(&r, 1) ? 3 : 2, plmn->mnc))
            return 0;
        plmn->reserved = take(&r, 1) == 0;
    }

    out->tracking_area = (int)take(&r, 16);
    out->cell_identity = take(&r, 28);
    out->barred = take(&r, 1) == 0;
    take(&r, 1);                        /* reselection within the frequency */
    take(&r, 1);                        /* closed to all but a group */
    if (has_csg)
        take(&r, 27);

    /* The level needed to camp: 49 values, and an offset from 1 to 8. */
    i = (int)take(&r, 1);
    if (take(&r, 6) > 48)
        return 0;
    if (i)
        take(&r, 3);
    if (has_max_power)
        take(&r, 6);
    out->band = (int)take(&r, 6) + 1;
    return !r.short_of;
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
