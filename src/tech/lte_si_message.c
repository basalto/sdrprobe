#include "tech/lte_si_message.h"

#include <stdio.h>
#include <string.h>

#include "tech/packed_bits.h"

/* The additions of SIB2 in their order, and the one with the 5G flags. */
#define SIB2_NR_ADDITION 9
/* The blocks that carry a length begin with SIB12; SIB24 is the eleventh. */
#define SIB24_CHOICE 10

static int flag(struct packed_bits *r) {
    return (int)packed_take(r, 1);
}

/* SIB2's channels, which every handset shares. Their fields are passed over in
   groups that add up to what each part takes. */
static void skip_channels(struct packed_bits *r) {
    int extended = flag(r), access_extended = flag(r), grouped = flag(r);

    packed_take(r, 4);                         /* random access */
    if (grouped) {
        int group_extended = flag(r);

        packed_take(r, 4 + 2 + 3);
        if (group_extended)
            packed_additions(r, 0, NULL);
    }
    packed_take(r, (2 + 4) + (4 + 3 + 3) + 3);
    if (access_extended)
        packed_additions(r, 0, NULL);
    packed_take(r, 2 + (2 + 3));               /* this block's, and paging */
    packed_take(r, 10 + 6 + 1 + 4 + 7);
    packed_take(r, 7 + 2);                     /* the shared channels */
    packed_take(r, (2 + 1 + 7 + 1) + (1 + 5 + 1 + 3));
    packed_take(r, 2 + 7 + 3 + 11);            /* uplink control, sounding */
    if (flag(r))
        packed_take(r, 1 + 3 + 4 + 1);
    packed_take(r, 8 + 3 + 5 + (2 + 2 + 2 + 2 + 2) + 3);     /* power */
    packed_take(r, 1);
    if (extended)
        packed_additions(r, 0, NULL);
}

static void take_offers(struct packed_bits *r, struct lte_sib2 *out) {
    int i;

    if (!flag(r))
        return;
    out->count = (int)packed_take(r, 3) + 1;
    for (i = 0; i < out->count && i < LTE_PLMN_MAX; i++)
        out->nr_offered[i] = flag(r);
    if (out->count > LTE_PLMN_MAX)
        r->short_of = 1;
}

static void take_sib2(struct packed_bits *r, struct lte_sib2 *out) {
    int extended = flag(r), has_barring = flag(r), has_broadcast = flag(r);
    int timers_extended, has_uplink, has_width;

    if (has_barring) {
        int signalling = flag(r), data = flag(r);

        packed_take(r, 1 + (4 + 3 + 5) * (signalling + data));
    }
    skip_channels(r);
    timers_extended = flag(r);
    packed_take(r, 18);
    if (timers_extended)
        packed_additions(r, 0, NULL);
    has_uplink = flag(r);
    has_width = flag(r);
    packed_take(r, 16 * has_uplink + 3 * has_width + 5);
    if (has_broadcast) {
        int count = (int)packed_take(r, 3) + 1;

        while (count--) {
            packed_take(r, 3 + 3);
            packed_take(r, flag(r) ? 24 : 6);
        }
    }
    packed_take(r, 3);
    if (extended) {
        struct packed_bits offers;

        if (packed_additions(r, SIB2_NR_ADDITION, &offers)) {
            take_offers(&offers, out);
            r->short_of |= offers.short_of;
        }
    }
}

/* The global frequency raster (38.104 table 5.4.2.1-1), or 0. */
static double nr_arfcn_hz(int n) {
    if (n < 600000)
        return 5e3 * n;
    if (n < 2016667)
        return 3e9 + 15e3 * (n - 600000);
    return n <= 3279165 ? 24250.08e6 + 60e3 * (n - 2016667) : 0.0;
}

/* A list of bands, and the first of them. */
static int take_bands(struct packed_bits *r) {
    int count = (int)packed_take(r, 5), first = (int)packed_take(r, 10) + 1;

    packed_take(r, 10 * count);
    return first;
}

static void take_frequency(struct packed_bits *r,
                           struct lte_nr_frequency *out) {
    static const int spacings[4] = { 15, 30, 120, 240 };
    static const int offset_bits[8] = { 3, 4, 5, 6, 7, 8, 0, 0 };
    enum { BANDS, UPLINK_BANDS, TIMING, RSSI, PRIORITY, SUB_PRIORITY, QUALITY,
           UPLINK_LEVEL, POWER, LEAST_QUALITY, AVERAGED, INDEX, OPTIONS };
    int extended = flag(r), has[OPTIONS], i;

    for (i = 0; i < OPTIONS; i++)
        has[i] = flag(r);
    out->hz = nr_arfcn_hz((int)packed_take(r, 22));
    out->band = has[BANDS] ? take_bands(r) : 0;
    if (has[UPLINK_BANDS])
        take_bands(r);
    if (has[TIMING]) {
        packed_take(r, offset_bits[packed_take(r, 3)]);
        packed_take(r, 3);
    }
    out->spacing_khz = spacings[packed_take(r, 2)];
    if (has[RSSI]) {
        packed_take(r, (int)packed_take(r, 7) + 1);
        packed_take(r, 2);
    }
    packed_take(r, 3 * has[PRIORITY] + 2 * has[SUB_PRIORITY]);
    packed_take(r, 5 + 5 + 10 * has[QUALITY]);
    packed_take(r, 6 + 6 * has[UPLINK_LEVEL] + 6);
    if (has[POWER])
        for (i = (int)packed_take(r, 3) + 1; i; i--)
            packed_take(r, flag(r) ? 6 + 3 : 3);
    packed_take(r, 5 * has[LEAST_QUALITY] + 1 + 4 * has[AVERAGED]);
    if (has[INDEX]) {
        int given = flag(r) + flag(r) + flag(r);

        packed_take(r, 7 * given);
    }
    if (extended)
        packed_additions(r, 0, NULL);
    if (out->hz <= 0.0)
        r->short_of = 1;
}

static void take_sib24(struct packed_bits *r, struct lte_sib24 *out) {
    int has_list, i;

    packed_take(r, 1);                         /* additions, after it all */
    has_list = flag(r);
    packed_take(r, 2);
    if (!has_list)
        return;
    out->count = (int)packed_take(r, 3) + 1;
    for (i = 0; i < out->count; i++)
        take_frequency(r, &out->frequency[i]);
}

int lte_si_parse(const uint8_t *bits, int count, struct lte_si_message *out) {
    struct packed_bits r = { bits, count, 0, 0 };
    int blocks;

    memset(out, 0, sizeof(*out));
    /* Which message this is: the second bit is 1 for SIB1, and the third opens
       what the first release did not have. */
    if (!bits || packed_take(&r, 3) != 0)
        return 0;
    packed_take(&r, 1);
    for (blocks = (int)packed_take(&r, 5) + 1; blocks && !r.short_of;
         blocks--) {
        if (flag(&r)) {
            struct packed_bits inside;
            int which = (int)packed_take(&r, 7);

            packed_open(&r, &inside);
            if (which == SIB24_CHOICE) {
                take_sib24(&inside, &out->sib24);
                out->has_sib24 = 1;
                r.short_of |= inside.short_of;
            }
            continue;
        }
        if (packed_take(&r, 4) != 0)
            break;                 /* SIB3 to SIB11: no length, not walked */
        take_sib2(&r, &out->sib2);
        out->has_sib2 = 1;
    }
    if (r.short_of) {
        memset(out, 0, sizeof(*out));
        return 0;
    }
    return 1;
}

const char *lte_si_state_name(enum lte_si_state state) {
    switch (state) {
    case LTE_SI_UNASKED:  return "unasked";
    case LTE_SI_READING:  return "reading";
    case LTE_SI_READ:     return "read";
    case LTE_SI_ABSENT:   return "absent";
    case LTE_SI_UNLISTED: return "unlisted";
    case LTE_SI_MISSED:   return "missed";
    }
    return "?";
}

static const char *offered(const struct lte_sib2 *sib2, int n) {
    return n < sib2->count && sib2->nr_offered[n] ? "offered"
                                                  : "not indicated";
}

void lte_nr_offer(const struct lte_says_nr *nr,
                  const struct lte_sib1_message *who, char *out, size_t cap) {
    size_t used = 0;
    int same = 1, n;

    if (nr->offer_state != LTE_SI_READ) {
        snprintf(out, cap, "%s", nr->offer_state == LTE_SI_UNASKED   ? "--"
                                 : nr->offer_state == LTE_SI_READING ? "being read"
                                                  : "SIB2 did not read");
        return;
    }
    for (n = 1; n < who->plmn_count; n++)
        same &= !strcmp(offered(&nr->sib2, n), offered(&nr->sib2, 0));
    if (same) {
        snprintf(out, cap, "%s", offered(&nr->sib2, 0));
        return;
    }
    for (n = 0; n < who->plmn_count && used < cap; n++)
        used += (size_t)snprintf(out + used, cap - used, "%s%s-%s %s",
                                 n ? ", " : "", who->plmn[n].mcc,
                                 who->plmn[n].mnc, offered(&nr->sib2, n));
}

void lte_nr_label(const struct lte_nr_frequency *f, char *out, size_t cap) {
    char band[24] = "";

    if (f->band)
        snprintf(band, sizeof(band), ", band %d", f->band);
    snprintf(out, cap, "%.2f MHz%s, %d kHz", f->hz / 1e6, band,
             f->spacing_khz);
}

const char *lte_nr_no_list(const struct lte_says_nr *nr) {
    switch (nr->list_state) {
    case LTE_SI_READ:
        return nr->sib24.count ? "" : "SIB24 names no frequency";
    case LTE_SI_UNASKED:  return "--";
    case LTE_SI_READING:  return "being read";
    case LTE_SI_ABSENT:   return "the cell sends none";
    case LTE_SI_UNLISTED: return "whether it sends any did not read";
    case LTE_SI_MISSED:   return "it sends them, and they were missed";
    }
    return "--";
}
