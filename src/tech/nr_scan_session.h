#ifndef NR_SCAN_SESSION_H
#define NR_SCAN_SESSION_H

#include <stddef.h>
#include <stdint.h>

#include "core/hertz.h"
#include "tech/nr_scan.h"
#include "tech/nr_whose.h"

/*
 * A 5G band scan, one look after another: the sweep, asking again about what
 * did not read, and looking wider for whose each cell is.
 *
 * It does not touch the receiver and it takes no samples. It says where the
 * next look is, and is handed the look, or told that there will be none. Which
 * tunings cover a band, and which cells stay, are nr_scan.h's.
 */

enum nr_scan_phase {
    NR_SCAN_IDLE,
    NR_SCAN_SWEEP,           /* walking the band */
    NR_SCAN_CONFIRM,         /* asking again about what did not read */
    NR_SCAN_WHOSE            /* looking wider for SIB1 */
};

struct nr_scan_session {
    const struct nr_band *band;      /* NULL until one has been started */
    enum nr_scan_phase phase;
    int tunings, tuning;     /* in the sweep, and the one being looked at */
    int looks;               /* tunings looked at */
    int only_gscn;           /* the one frequency a scan is of, or 0 */
    int asks_sib1;           /* the wider rate is there to be had */
    double centre_hz;        /* of the look being taken */
    int gscn;                /* the frequency asked about after the sweep */
    int stopped;             /* ended by a stop, not by running out of work */
    char problem[200];       /* why it could not start, or go on */
    struct nr_scan_list list;
};

/* One look: NR_SCAN_LOOK_SECONDS unbroken, at the rate of the block's
   spacing. */
struct nr_scan_look {
    const float *i, *q;
    int spacing_khz;
    hertz tuned_hz;
    double ended_at;
    /* The same look at NR_WIDE_RATE_HZ, or NULL. SIB1 is taken out of these as
       it is read, and `i` and `q` may be the same samples. */
    float *wide_i, *wide_q;
    size_t wide_pairs;
};

/* What a look had in it, for whoever keeps a log. */
struct nr_scan_heard {
    struct nr_cell cells[NR_WHOSE_CELLS_MAX];
    int count;
    struct nr_whose_asked asked[2 * NR_WHOSE_CELLS_MAX];
    int asked_count;
};

/* Nothing found and nothing said. */
void nr_scan_session_clear(struct nr_scan_session *s);

/*
 * Begin one of a band, or of one frequency in it when `only_gscn` is not 0. A
 * recording is at one tuning, so its sweep is one look. `asks_sib1` is
 * nr_scan_can_ask_sib1().
 */
void nr_scan_session_begin(struct nr_scan_session *s,
                           const struct nr_band *band, int only_gscn,
                           int receiver, int asks_sib1);

static inline int nr_scan_session_running(const struct nr_scan_session *s) {
    return s->phase != NR_SCAN_IDLE;
}

/* Where the next look is to be taken, and at what rate. Returns 0 when there is
   none left to take, and the scan is over. */
int nr_scan_session_next(struct nr_scan_session *s, double *centre_hz,
                         uint32_t *rate_hz);

/* When the look being taken should end: `now`, or up to a cycle of SIB1
   later. */
double nr_scan_session_due(const struct nr_scan_session *s, double now);

/* Search the look that was asked for and list what is in it. */
void nr_scan_session_look(struct nr_scan_session *s,
                          const struct nr_scan_look *look,
                          struct nr_scan_heard *out);

/* There will be no more looks: a recording has ended, or `why` says what went
   wrong. The first reason given is the one that stays. */
void nr_scan_session_give_up(struct nr_scan_session *s, const char *why);

/* Somebody asked for it to stop. What has not been settled says so. */
void nr_scan_session_stop(struct nr_scan_session *s);

/* The cells in a look at these references, which are offsets from its tuning.
   The ones on the list are asked for by name as well. */
int nr_scan_search(const struct nr_scan_look *look, const double *references,
                   int reference_count, const struct nr_scan_list *list,
                   struct nr_cell cells[NR_WHOSE_CELLS_MAX]);

#endif
