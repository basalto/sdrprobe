#ifndef NR_SCAN_H
#define NR_SCAN_H

#include <math.h>
#include <stddef.h>

#include "tech/nr_dsp.h"

/*
 * The 5G band scan's arithmetic: where a synchronisation block may be, which
 * tunings cover them all, and what stays on the list. No receiver.
 *
 * Above 3 GHz a block's reference is on a raster of 1.44 MHz: 3000 MHz + N of
 * them, numbered 7499 + N (38.104 table 5.4.3.1-1). Several fit in one
 * tuning, so a band is tens of tunings where LTE's is hundreds.
 */
#define NR_RASTER_BASE_HZ 3000000000.0
#define NR_RASTER_HZ 1440000.0
#define NR_GSCN_BASE 7499

struct nr_band {
    int band;
    int gscn_low, gscn_high; /* 38.104 table 5.4.3.3-1 */
};

static inline const struct nr_band *nr_band_for_number(int number) {
    static const struct nr_band bands[] = { { 78, 7711, 8051 } };
    size_t i;

    for (i = 0; i < sizeof(bands) / sizeof(bands[0]); i++)
        if (bands[i].band == number)
            return &bands[i];
    return NULL;
}

static inline double nr_gscn_hz(int gscn) {
    return NR_RASTER_BASE_HZ + (gscn - NR_GSCN_BASE) * NR_RASTER_HZ;
}
static inline int nr_gscn_at(double hz) {
    return NR_GSCN_BASE + (int)lround((hz - NR_RASTER_BASE_HZ) / NR_RASTER_HZ);
}

/* Whether a receiver can walk the band: all of it, at the rate a block takes.
   An RTL-SDR fails both. */
static inline int nr_band_reachable(const struct nr_band *band,
                                    double lower_hz, double upper_hz,
                                    double rate_max_hz) {
    return lower_hz <= nr_gscn_hz(band->gscn_low) &&
           upper_hz >= nr_gscn_hz(band->gscn_high) &&
           rate_max_hz >= NR_SAMPLE_RATE_HZ;
}

/*
 * The references one tuning looks at, three either side of the middle one. The
 * furthest sequence then ends 6.2 MHz out, inside the 80% of the span that the
 * receiver's filters leave flat.
 */
#define NR_SCAN_EACH_SIDE 3
#define NR_SCAN_PER_TUNING (2 * NR_SCAN_EACH_SIDE + 1)

static inline int nr_scan_tunings(const struct nr_band *band) {
    int points = band->gscn_high - band->gscn_low + 1;

    return (points + NR_SCAN_PER_TUNING - 1) / NR_SCAN_PER_TUNING;
}

/* The block reference a tuning is centred on. */
static inline int nr_scan_centre(const struct nr_band *band, int tuning) {
    return band->gscn_low + NR_SCAN_EACH_SIDE + tuning * NR_SCAN_PER_TUNING;
}

/* The references within reach of `centre_hz` that the band has, as offsets
   from it. Returns how many. */
static inline int nr_scan_references(const struct nr_band *band,
                                     double centre_hz,
                                     double out[NR_SCAN_PER_TUNING]) {
    int middle = nr_gscn_at(centre_hz);
    int gscn, count = 0;

    for (gscn = middle - NR_SCAN_EACH_SIDE; gscn <= middle + NR_SCAN_EACH_SIDE;
         gscn++)
        if (gscn >= band->gscn_low && gscn <= band->gscn_high)
            out[count++] = nr_gscn_hz(gscn) - centre_hz;
    return count;
}

/* One look: this many periods, unbroken. */
#define NR_SCAN_PERIODS 4
#define NR_SCAN_LOOK_PAIRS ((size_t)NR_SCAN_PERIODS * NR_PERIOD_SAMPLES)

/*
 * A look that finds a cell is not yet a cell. One whose broadcast read is:
 * chance does not pass 24 bits of parity. Everything else is asked about again
 * at the end, in samples of its own, and stays if it then reads, or is found
 * in NR_SCAN_CONFIRM_AGREE of NR_SCAN_CONFIRM_LOOKS.
 */
#define NR_SCAN_CONFIRM_LOOKS 3
#define NR_SCAN_CONFIRM_AGREE 2

#define NR_SCAN_MAX_FOUND 48

struct nr_found_cell {
    int gscn;
    struct nr_cell cell;     /* the strongest look at it, with every look's
                                reads and the last message */
    int agreed;              /* of the looks that asked again */
};

struct nr_scan_list {
    struct nr_found_cell found[NR_SCAN_MAX_FOUND];
    int count;
    int dropped;             /* found once and not again */
};

static inline struct nr_found_cell *nr_scan_find(struct nr_scan_list *list,
                                                 int gscn, int pci) {
    int i;

    for (i = 0; i < list->count; i++)
        if (list->found[i].gscn == gscn && list->found[i].cell.pci == pci)
            return &list->found[i];
    return NULL;
}

/* What the sweep found in one tuning. */
static inline void nr_scan_take(struct nr_scan_list *list, double centre_hz,
                                const struct nr_cell *cells, int count) {
    int i;

    for (i = 0; i < count; i++) {
        int gscn = nr_gscn_at(centre_hz + cells[i].reference_hz);

        if (nr_scan_find(list, gscn, cells[i].pci) ||
            list->count >= NR_SCAN_MAX_FOUND)
            continue;
        list->found[list->count].gscn = gscn;
        list->found[list->count].cell = cells[i];
        list->found[list->count++].agreed = 0;
    }
}

/* What a second look at `gscn` found. A cell the sweep missed is taken as
   well, and has then been seen once. */
static inline void nr_scan_ask_again(struct nr_scan_list *list, int gscn,
                                     const struct nr_cell *cells, int count) {
    int i;

    for (i = 0; i < count; i++) {
        struct nr_found_cell *known = nr_scan_find(list, gscn, cells[i].pci);

        if (known) {
            int reads = known->cell.reads + cells[i].reads;
            struct nr_mib mib = cells[i].reads ? cells[i].mib
                                               : known->cell.mib;

            known->agreed++;
            if (cells[i].pss > known->cell.pss)
                known->cell = cells[i];
            known->cell.reads = reads;
            known->cell.mib = mib;
        } else {
            nr_scan_take(list, nr_gscn_hz(gscn) - cells[i].reference_hz,
                         &cells[i], 1);
        }
    }
}

/* Nothing more to ask at `gscn`: everything found there has been read. */
static inline int nr_scan_answered(const struct nr_scan_list *list, int gscn) {
    int i;

    for (i = 0; i < list->count; i++)
        if (list->found[i].gscn == gscn && !list->found[i].cell.reads)
            return 0;
    return 1;
}

/* Drop what neither read nor came back. */
static inline void nr_scan_settle(struct nr_scan_list *list) {
    int i, kept = 0;

    for (i = 0; i < list->count; i++)
        if (list->found[i].cell.reads ||
            list->found[i].agreed >= NR_SCAN_CONFIRM_AGREE)
            list->found[kept++] = list->found[i];
    list->dropped = list->count - kept;
    list->count = kept;
}

#endif
