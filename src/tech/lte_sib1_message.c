#include "tech/lte_sib1_message.h"

#include <stdio.h>
#include <string.h>

#include "tech/packed_bits.h"

int lte_sib1_parse(const uint8_t *bits, int count,
                   struct lte_sib1_message *out) {
    struct packed_bits r = { bits, count, 0, 0 };
    int has_max_power, has_csg, i;

    if (!bits || !out || count < 0)
        return 0;
    memset(out, 0, sizeof(*out));

    /* Which message this is. The first bit opens an extension nobody has
       defined; the second is 1 for this block and 0 for all the others. */
    if (packed_take(&r, 1) != 0 || packed_take(&r, 1) != 1)
        return 0;

    has_max_power = (int)packed_take(&r, 1);
    packed_take(&r, 2);            /* the TDD arrangement, extensions */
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
