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
 * furthest sequence then ends 6.24 MHz out, of 7.68 received, and a cell there
 * was found as often as one in the middle. Its broadcast is wider and ends at
 * 7.92, so that far out some of it is lost. A receiver is tuned to a cell
 * before it is asked again; a capture cannot be.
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
#define NR_SCAN_LOOK_SECONDS ((double)NR_SCAN_LOOK_PAIRS / NR_SAMPLE_RATE_HZ)

/* What to do about a look not yet taken, given the seconds of unbroken samples
   kept so far. */
enum nr_look_step {
    NR_LOOK_WAIT,
    NR_LOOK_AFRESH,          /* the samples broke: keep from here on */
    NR_LOOK_READY,
    NR_LOOK_NO_MORE,         /* the capture has ended */
    NR_LOOK_LATE
};

static inline enum nr_look_step nr_look_step(int broken, double kept_seconds,
                                             int ended, int late) {
    if (broken)
        return NR_LOOK_AFRESH;
    if (kept_seconds >= NR_SCAN_LOOK_SECONDS)
        return NR_LOOK_READY;
    return ended ? NR_LOOK_NO_MORE : late ? NR_LOOK_LATE : NR_LOOK_WAIT;
}

/* Whether a capture is what its command line and this scan take it for: at
   this rate, and tuned where it was said to be. 0 is a sidecar that does not
   say. A block is searched for within 15 kHz or so of its reference. */
#define NR_CAPTURE_TOLERANCE_HZ 10e3
static inline int nr_capture_rate_ok(double recorded_hz) {
    return recorded_hz <= 0.0 || recorded_hz == NR_SAMPLE_RATE_HZ;
}
static inline int nr_capture_tuning_ok(double recorded_hz, double said_hz) {
    return recorded_hz <= 0.0 ||
           fabs(recorded_hz - said_hz) <= NR_CAPTURE_TOLERANCE_HZ;
}

/*
 * A look that finds a cell is not yet a cell. One whose broadcast read is:
 * chance does not pass 24 bits of parity. Everything else is asked about again
 * at the end, in samples of its own, and stays if it then reads, or is found
 * in NR_SCAN_CONFIRM_AGREE of NR_SCAN_CONFIRM_LOOKS.
 *
 * What the sweep does not see at all is not asked about: one look is all a
 * silent frequency gets. The weakest cell met so far was seen in 2 looks of 12
 * and never read, and looks twice as long saw it in 2 of 6, so there is
 * nothing to be had by looking longer.
 */
#define NR_SCAN_CONFIRM_LOOKS 3
#define NR_SCAN_CONFIRM_AGREE 2

#define NR_SCAN_MAX_FOUND 48

struct nr_found_cell {
    int gscn;
    struct nr_cell cell;     /* the strongest look at it, with every look's
                                reads and the last message */
    int asked;               /* how often its frequency was asked again */
    int agreed;              /* and how many of those found it */
};

struct nr_scan_list {
    struct nr_found_cell found[NR_SCAN_MAX_FOUND];
    int count;
    int dropped;             /* asked about again and not there */
};

enum nr_standing {
    NR_CELL_GONE,            /* neither read nor came back */
    NR_CELL_UNASKED,         /* the scan ended before it could be settled */
    NR_CELL_UNREAD,          /* came back, and never read */
    NR_CELL_READ
};

static inline enum nr_standing
nr_scan_standing(const struct nr_found_cell *found) {
    int left = NR_SCAN_CONFIRM_LOOKS - found->asked;

    if (found->cell.reads)
        return NR_CELL_READ;
    if (found->agreed >= NR_SCAN_CONFIRM_AGREE)
        return NR_CELL_UNREAD;
    return left > 0 && found->agreed + left >= NR_SCAN_CONFIRM_AGREE
               ? NR_CELL_UNASKED : NR_CELL_GONE;
}

static inline const char *nr_standing_name(enum nr_standing standing) {
    static const char *const names[] = { "gone", "unasked", "unread", "read" };

    return names[standing];
}

static inline struct nr_found_cell *nr_scan_find(struct nr_scan_list *list,
                                                 int gscn, int pci) {
    int i;

    for (i = 0; i < list->count; i++)
        if (list->found[i].gscn == gscn && list->found[i].cell.pci == pci)
            return &list->found[i];
    return NULL;
}

/* List a cell not listed yet. NULL when there is no room. */
static inline struct nr_found_cell *nr_scan_add(struct nr_scan_list *list,
                                                int gscn,
                                                const struct nr_cell *cell) {
    struct nr_found_cell *added;

    if (list->count >= NR_SCAN_MAX_FOUND)
        return NULL;
    added = &list->found[list->count++];
    added->gscn = gscn;
    added->cell = *cell;
    added->asked = added->agreed = 0;
    return added;
}

/* What the sweep found in one tuning. */
static inline void nr_scan_take(struct nr_scan_list *list, double centre_hz,
                                const struct nr_cell *cells, int count) {
    int i;

    for (i = 0; i < count; i++) {
        int gscn = nr_gscn_at(centre_hz + cells[i].reference_hz);

        if (!nr_scan_find(list, gscn, cells[i].pci))
            nr_scan_add(list, gscn, &cells[i]);
    }
}

/* What another look at `gscn` found. A cell the sweep missed is listed as
   well, and this look counts for it as for any other. */
static inline void nr_scan_ask_again(struct nr_scan_list *list, int gscn,
                                     const struct nr_cell *cells, int count) {
    int i, asked = 0;

    for (i = 0; i < list->count; i++)
        if (list->found[i].gscn == gscn)
            asked = ++list->found[i].asked;
    for (i = 0; i < count; i++) {
        struct nr_found_cell *known = nr_scan_find(list, gscn, cells[i].pci);

        if (known) {
            int reads = known->cell.reads + cells[i].reads;
            struct nr_mib mib = cells[i].reads ? cells[i].mib
                                               : known->cell.mib;

            if (cells[i].pss > known->cell.pss)
                known->cell = cells[i];
            known->cell.reads = reads;
            known->cell.mib = mib;
        } else if ((known = nr_scan_add(list, gscn, &cells[i]))) {
            known->asked = asked;
        } else {
            continue;
        }
        known->agreed++;
    }
}

/* The frequency to ask about next: one with something not read and looks left,
   and of those the least asked, so that a capture's end is shared out. -1 when
   there is nothing to ask. */
static inline int nr_scan_next(const struct nr_scan_list *list) {
    int i, fewest = NR_SCAN_CONFIRM_LOOKS, gscn = -1;

    for (i = 0; i < list->count; i++)
        if (!list->found[i].cell.reads && list->found[i].asked < fewest) {
            fewest = list->found[i].asked;
            gscn = list->found[i].gscn;
        }
    return gscn;
}

/* Drop what was asked about and is not there. */
static inline void nr_scan_settle(struct nr_scan_list *list) {
    int i, kept = 0;

    for (i = 0; i < list->count; i++)
        if (nr_scan_standing(&list->found[i]) != NR_CELL_GONE)
            list->found[kept++] = list->found[i];
    list->dropped = list->count - kept;
    list->count = kept;
}

#endif
