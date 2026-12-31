#ifndef NR_SCAN_H
#define NR_SCAN_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "tech/nr_dsp.h"
#include "tech/nr_sib1.h"
#include "tech/nr_sib1_message.h"

/*
 * The 5G band scan's arithmetic: where a synchronisation block may be, which
 * tunings cover them all, and what stays on the list. No receiver.
 *
 * Above 3 GHz a block's reference is on a raster of 1.44 MHz: 3000 MHz + N of
 * them, numbered 7499 + N (38.104 table 5.4.3.1-1). Below, there are three
 * together, at 50, 150 and 250 kHz over every 1.2 MHz, numbered 3N - 1 to
 * 3N + 1. Several fit in one tuning, so a band is tens of tunings where LTE's
 * is hundreds.
 */
#define NR_RASTER_BASE_HZ 3000000000.0
#define NR_RASTER_HZ 1440000.0
#define NR_GSCN_BASE 7499
#define NR_LOW_RASTER_HZ 1200000.0
#define NR_LOW_STEP_HZ 100000.0

struct nr_band {
    int band;
    int spacing_khz;         /* of the block's subcarriers */
    int gscn_low, gscn_high; /* 38.104 table 5.4.3.3-1 */
};

#define NR_BANDS_MAX 6

/* By number. Band 38 may also have blocks at 15 kHz, at ten places of their
   own, and those are not looked for. NULL past the last. */
static inline const struct nr_band *nr_band_at(int index) {
    static const struct nr_band bands[NR_BANDS_MAX] = {
        { 1, 15, 5279, 5419 }, { 3, 15, 4517, 4693 }, { 7, 15, 6554, 6718 },
        { 28, 15, 1901, 2002 }, { 38, 30, 6437, 6538 }, { 78, 30, 7711, 8051 }
    };

    return index >= 0 && index < NR_BANDS_MAX ? &bands[index] : NULL;
}

static inline const struct nr_band *nr_band_for_number(int number) {
    const struct nr_band *band;
    int i;

    for (i = 0; (band = nr_band_at(i)); i++)
        if (band->band == number)
            return band;
    return NULL;
}

/* The looks at a single frequency, where a band's sweep gives each tuning one:
   somebody asked about this one. */
#define NR_SCAN_ONLY_LOOKS 3

static inline double nr_gscn_hz(int gscn) {
    if (gscn < NR_GSCN_BASE) {
        int n = (gscn + 1) / 3;

        return n * NR_LOW_RASTER_HZ + 50e3 +
               (gscn + 1 - 3 * n) * NR_LOW_STEP_HZ;
    }
    return NR_RASTER_BASE_HZ + (gscn - NR_GSCN_BASE) * NR_RASTER_HZ;
}

/* The nearest to a frequency. */
static inline int nr_gscn_at(double hz) {
    if (hz < NR_RASTER_BASE_HZ - NR_LOW_RASTER_HZ / 2) {
        int n = (int)lround((hz - 150e3) / NR_LOW_RASTER_HZ);
        int m = (int)lround((hz - 50e3 - n * NR_LOW_RASTER_HZ) /
                            NR_LOW_STEP_HZ);

        return 3 * n - 1 + (m < 0 ? 0 : m > 2 ? 2 : m);
    }
    return NR_GSCN_BASE + (int)lround((hz - NR_RASTER_BASE_HZ) / NR_RASTER_HZ);
}

/* The band a block at this frequency is in, of those looked for here, and its
   number on the raster. NULL when there is none, or the frequency is not on
   it. No two of the bands overlap. */
static inline const struct nr_band *nr_band_holding(double hz, int *gscn) {
    const struct nr_band *band;
    int at = hz > 0.0 ? nr_gscn_at(hz) : 0, i;

    if (at <= 0 || fabs(nr_gscn_hz(at) - hz) > 1e3)
        return NULL;
    for (i = 0; (band = nr_band_at(i)); i++)
        if (at >= band->gscn_low && at <= band->gscn_high) {
            *gscn = at;
            return band;
        }
    return NULL;
}

/* Whether a receiver can walk the band: all of it, at the rate a block takes.
   An RTL-SDR is too slow for any. */
static inline int nr_band_reachable(const struct nr_band *band,
                                    double lower_hz, double upper_hz,
                                    double rate_max_hz) {
    return lower_hz <= nr_gscn_hz(band->gscn_low) &&
           upper_hz >= nr_gscn_hz(band->gscn_high) &&
           rate_max_hz >= nr_rate_hz(band->spacing_khz);
}

/*
 * The references one tuning looks at. Above 3 GHz, three either side of the
 * middle one: the furthest sequence then ends 6.24 MHz out, of 7.68 received,
 * and a cell there was found as often as one in the middle. Its broadcast is
 * wider and ends at 7.92, so that far out some of it is lost. A receiver is
 * tuned to a cell before it is asked again; a capture cannot be.
 *
 * Below, four threes of them, either side of the tuning. The furthest is
 * 1.9 MHz out, so its sequence ends at 2.86 of the 3.84 received where the
 * spacing is 15 kHz, and its broadcast at 3.7.
 */
#define NR_SCAN_EACH_SIDE 3
#define NR_SCAN_LOW_PER_TUNING 12
#define NR_SCAN_LOW_REACH_HZ 1900000.0
#define NR_SCAN_PER_TUNING NR_SCAN_LOW_PER_TUNING     /* the most of either */

/* Which of the two rasters its blocks are on. */
static inline int nr_band_below_3ghz(const struct nr_band *band) {
    return band->gscn_low < NR_GSCN_BASE;
}

static inline int nr_scan_per_tuning(const struct nr_band *band) {
    return nr_band_below_3ghz(band) ? NR_SCAN_LOW_PER_TUNING
                                         : 2 * NR_SCAN_EACH_SIDE + 1;
}

static inline int nr_scan_tunings(const struct nr_band *band) {
    int points = band->gscn_high - band->gscn_low + 1;
    int each = nr_scan_per_tuning(band);

    return (points + each - 1) / each;
}

/* Where a tuning is centred: on the middle reference, or between two. */
static inline double nr_scan_centre_hz(const struct nr_band *band,
                                       int tuning) {
    int first = band->gscn_low + tuning * nr_scan_per_tuning(band);

    return nr_band_below_3ghz(band)
               ? nr_gscn_hz(first) + NR_SCAN_LOW_REACH_HZ
               : nr_gscn_hz(first + NR_SCAN_EACH_SIDE);
}

/* How far from a tuning a reference may be to be looked at. */
static inline double nr_scan_reach_hz(const struct nr_band *band) {
    return nr_band_below_3ghz(band)
               ? NR_SCAN_LOW_REACH_HZ + NR_LOW_STEP_HZ / 2
               : (NR_SCAN_EACH_SIDE + 0.5) * NR_RASTER_HZ;
}

/* The references within reach of `centre_hz` that the band has, as offsets
   from it. Returns how many. */
static inline int nr_scan_references(const struct nr_band *band,
                                     double centre_hz,
                                     double out[NR_SCAN_PER_TUNING]) {
    double reach = nr_scan_reach_hz(band);
    int gscn, count = 0;

    for (gscn = band->gscn_low;
         gscn <= band->gscn_high && count < nr_scan_per_tuning(band); gscn++) {
        double away = nr_gscn_hz(gscn) - centre_hz;

        if (away > -reach && away <= reach)
            out[count++] = away;
    }
    return count;
}

/* One look: this many periods, unbroken. */
#define NR_SCAN_PERIODS 4
#define NR_SCAN_LOOK_PAIRS ((size_t)NR_SCAN_PERIODS * NR_PERIOD_SAMPLES)
#define NR_SCAN_LOOK_SECONDS ((double)NR_SCAN_LOOK_PAIRS / NR_SAMPLE_RATE_HZ)

/* The same time at the rate of either spacing. */
static inline size_t nr_scan_look_pairs(int spacing_khz) {
    return NR_SCAN_PERIODS * nr_period_samples(spacing_khz);
}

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

/* The rates a capture may be at: the search's, twice that, or the one with room
   for SIB1 as well, which at 30 kHz is the same. */
static inline int nr_scan_rate_ok(const struct nr_band *band, double rate_hz) {
    return rate_hz == nr_rate_hz(band->spacing_khz) ||
           rate_hz == 2 * nr_rate_hz(band->spacing_khz) ||
           rate_hz == NR_WIDE_RATE_HZ;
}

/* SIB1 is read only at its block's own spacing, 15 or 30 kHz. */
static inline int nr_sib1_readable(const struct nr_cell *cell) {
    return cell->mib.common_spacing_khz == cell->spacing_khz;
}

/* Whether SIB1 can be asked for: a receiver goes to the wider rate for it, and
   a capture has to be at that rate already. */
static inline int nr_scan_can_ask_sib1(int receiver, double rate_max_hz,
                                       double rate_hz) {
    return receiver ? rate_max_hz >= NR_WIDE_RATE_HZ
                    : rate_hz == NR_WIDE_RATE_HZ;
}

/* Whether a capture is what its command line takes it for: at that rate, and
   tuned where it was said to be. 0 is a sidecar that does not say. A block is
   searched for within 15 kHz or so of its reference. */
#define NR_CAPTURE_TOLERANCE_HZ 10e3
static inline int nr_capture_rate_ok(double recorded_hz, double said_hz) {
    return recorded_hz <= 0.0 || recorded_hz == said_hz;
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
    int sib1_looks;          /* looks wide enough for SIB1 since it first
                                read, up to the one that had it */
    double sib1_looked_at;   /* when the last wide look at its frequency
                                ended, or 0 */
    struct nr_shared_sum heard;      /* of SIB1, while it does not read */
    struct nr_sib1_message sib1;     /* with no operator until one reads */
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

/*
 * A scan under way. nr_runtime.c moves it one step at a time, because the
 * serve loop has a page to feed between two looks.
 */
enum nr_scan_phase {
    NR_SCAN_IDLE,
    NR_SCAN_SWEEP,           /* walking the band */
    NR_SCAN_CONFIRM,         /* asking again about what did not read */
    NR_SCAN_WHOSE            /* looking wider for SIB1 */
};

struct nr_look;

struct nr_band_scan {
    const struct nr_band *band;      /* NULL until one has been started */
    enum nr_scan_phase phase;
    int tunings, tuning;     /* in the sweep, and the one being looked at */
    int looks;               /* tunings looked at */
    int only_gscn;           /* the one frequency a scan is of, or 0 */
    double centre_hz;        /* of the look being taken */
    int gscn;                /* the frequency asked about after the sweep */
    int stopped;             /* ended by a stop, not by running out of work */
    int moved;               /* ended by something else tuning the receiver */
    char problem[200];       /* why it could not start, or go on */
    struct nr_look *look;    /* nr_runtime.c's, held while a scan runs */
    uint64_t began;          /* the stream's position when the scan started */
    struct nr_scan_list list;
};

/*
 * Whether a frequency an LTE cell names can be looked at in the 5G view, and an
 * empty string, or why it cannot. `bands` are those the receiver reaches, and
 * it has none for a recording.
 */
static inline const char *nr_frequency_refused(double hz, int spacing_khz,
                                               int receiver, const int *bands,
                                               int band_count) {
    const struct nr_band *band;
    int gscn, i;

    if (!receiver)
        return "a recording holds one tuning";
    band = nr_band_holding(hz, &gscn);
    for (i = 0; !band && nr_band_at(i); i++)
        if (hz >= nr_gscn_hz(nr_band_at(i)->gscn_low) &&
            hz <= nr_gscn_hz(nr_band_at(i)->gscn_high))
            return "not one of the places the 5G tab looks in this band";
    if (!band)
        return "the 5G tab does not cover this band";
    if (spacing_khz && spacing_khz != band->spacing_khz)
        return "the 5G tab does not look for this spacing here";
    for (i = 0; i < band_count; i++)
        if (bands[i] == band->band)
            return "";
    return "out of this receiver's reach";
}

/* Why a receiver that does not reach `band` cannot scan it. */
static inline void nr_scan_say_unreachable(const struct nr_band *band,
                                           char *out, size_t cap) {
    snprintf(out, cap, "This receiver cannot scan 5G band %d: that takes %.0f "
                       "to %.0f MHz at %.2f MS/s.", band->band,
             nr_gscn_hz(band->gscn_low) / 1e6,
             nr_gscn_hz(band->gscn_high) / 1e6,
             nr_rate_hz(band->spacing_khz) / 1e6);
}

/* The strongest cell on the list, or -1. */
static inline int nr_scan_strongest(const struct nr_scan_list *list) {
    int i, best = -1;

    for (i = 0; i < list->count; i++)
        if (best < 0 || list->found[i].cell.pss > list->found[best].cell.pss)
            best = i;
    return best;
}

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
    memset(added, 0, sizeof(*added));
    added->gscn = gscn;
    added->cell = *cell;
    return added;
}

/* Another look at a cell already listed. */
static inline void nr_scan_hear(struct nr_found_cell *known,
                                const struct nr_cell *cell) {
    int reads = known->cell.reads + cell->reads;
    struct nr_mib mib = cell->reads ? cell->mib : known->cell.mib;

    if (cell->pss > known->cell.pss)
        known->cell = *cell;
    known->cell.reads = reads;
    known->cell.mib = mib;
}

/* What the sweep found in one tuning. Two of them overlap, and a scan of one
   frequency looks there every time. */
static inline void nr_scan_take(struct nr_scan_list *list, double centre_hz,
                                const struct nr_cell *cells, int count) {
    int i;

    for (i = 0; i < count; i++) {
        int gscn = nr_gscn_at(centre_hz + cells[i].reference_hz);
        struct nr_found_cell *known = nr_scan_find(list, gscn, cells[i].pci);

        if (known)
            nr_scan_hear(known, &cells[i]);
        else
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
            nr_scan_hear(known, &cells[i]);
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
    list->dropped += list->count - kept;
    list->count = kept;
}

/*
 * Whose cell each is, once the list is settled. SIB1 takes a wider rate, so
 * every frequency with a cell that read is looked at again. The slowest cells
 * met so far send it every 160 ms and a look is half of that, so one look in
 * two has none to read.
 *
 * Which ones is not chance: looks of one frequency came about 330 ms apart, two
 * cycles and a little, and eight in a row could be at the same silent half. So
 * each is taken 100 ms further round the cycle than the one before. Three of
 * them cover all of it, and eight begin at its eight eighths, four of them with
 * the transmission inside.
 */
#define NR_SCAN_SIB1_LOOKS 8
#define NR_SIB1_CYCLE_SECONDS 0.16
#define NR_SIB1_STEP_SECONDS 0.1

/* When the next look at `gscn` should end: `now`, or up to a cycle later. */
static inline double nr_scan_sib1_due(const struct nr_scan_list *list, int gscn,
                                      double now) {
    double last = 0.0, due;
    int i;

    for (i = 0; i < list->count; i++)
        if (list->found[i].gscn == gscn && list->found[i].sib1_looked_at > last)
            last = list->found[i].sib1_looked_at;
    if (last <= 0.0)
        return now;
    due = last + NR_SIB1_STEP_SECONDS;
    if (due < now)
        due += NR_SIB1_CYCLE_SECONDS *
               ceil((now - due) / NR_SIB1_CYCLE_SECONDS);
    return due;
}

enum nr_sib1_standing {
    NR_SIB1_ABSENT,          /* the cell says that it sends none */
    NR_SIB1_UNASKED,         /* its looks are not over, or it takes none:
                                nr_sib1_readable() */
    NR_SIB1_UNREAD,          /* they are, and it did not read */
    NR_SIB1_READ
};

static inline enum nr_sib1_standing
nr_scan_sib1_standing(const struct nr_found_cell *found) {
    if (found->sib1.plmn_count)
        return NR_SIB1_READ;
    if (found->cell.reads && !nr_mib_has_sib1(&found->cell.mib))
        return NR_SIB1_ABSENT;
    return nr_sib1_readable(&found->cell) &&
                   found->sib1_looks >= NR_SCAN_SIB1_LOOKS
               ? NR_SIB1_UNREAD : NR_SIB1_UNASKED;
}

static inline const char *nr_sib1_standing_name(enum nr_sib1_standing s) {
    static const char *const names[] = { "absent", "unasked", "unread",
                                         "read" };

    return names[s];
}

/* Whether it has a SIB1 that can be read and has not been. */
static inline int nr_scan_sib1_wanted(const struct nr_found_cell *found) {
    enum nr_sib1_standing standing = nr_scan_sib1_standing(found);

    return found->cell.reads && nr_sib1_readable(&found->cell) &&
           (standing == NR_SIB1_UNASKED || standing == NR_SIB1_UNREAD);
}

/* The frequency to look at next for SIB1, the least looked at first, or -1. */
static inline int nr_scan_next_sib1(const struct nr_scan_list *list) {
    int i, fewest = NR_SCAN_SIB1_LOOKS, gscn = -1;

    for (i = 0; i < list->count; i++) {
        const struct nr_found_cell *found = &list->found[i];

        if (nr_scan_sib1_wanted(found) && found->sib1_looks < fewest) {
            fewest = found->sib1_looks;
            gscn = found->gscn;
        }
    }
    return gscn;
}

/* A look wide enough for SIB1 was taken at `gscn` and ended `at`. It counts for every cell
   there that has read and whose SIB1 has not, found in it or not, so that the
   looks come to an end. */
static inline void nr_scan_sib1_looked(struct nr_scan_list *list, int gscn,
                                       double at) {
    int i;

    for (i = 0; i < list->count; i++) {
        struct nr_found_cell *found = &list->found[i];

        if (found->gscn != gscn)
            continue;
        found->sib1_looked_at = at;
        if (found->cell.reads && !found->sib1.plmn_count)
            found->sib1_looks++;
    }
}

/* The entry of a cell whose broadcast read in such a look, listed now if it
   was not. NULL when it did not read, or there is no room. */
static inline struct nr_found_cell *
nr_scan_sib1_cell(struct nr_scan_list *list, int gscn,
                  const struct nr_cell *cell) {
    struct nr_found_cell *known = nr_scan_find(list, gscn, cell->pci);

    if (!cell->reads)
        return NULL;
    if (known && known->cell.reads) {
        known->cell.reads += cell->reads;
        known->cell.mib = cell->mib;
        return known;
    }
    if (known)
        known->cell = *cell;
    else
        known = nr_scan_add(list, gscn, cell);
    if (known)
        known->sib1_looks = 1;
    return known;
}

#endif
