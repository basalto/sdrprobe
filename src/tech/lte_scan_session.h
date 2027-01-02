#ifndef LTE_SCAN_SESSION_H
#define LTE_SCAN_SESSION_H

#include <stddef.h>
#include <stdint.h>

#include "core/hertz.h"
#include "tech/lte_remove.h"
#include "tech/lte_scan.h"
#include "tech/lte_sib1_session.h"

/*
 * A walk of one LTE band, block by block, with no receiver.
 *
 * lte_scan.h has the rules: the order of the channels, when a look is believed
 * and what keeps its place in the list. This has the sequence. The sweep walks
 * the band, the confirmation pass asks again of each cell it listed, and a
 * scan for operators then asks whose each one is.
 *
 * **It does not touch the receiver.** It says where it wants the tuning and is
 * told whether it got it, as survey_session.h and startup_session.h do. Nor
 * does it borrow the whole-cell rate the last pass needs: it asks for the read
 * to be stepped, and lte_sib1_session.h decides when that takes the rate.
 */

/* What a scan is for. Calibration wants carriers alone and has no use for what
   the last pass costs, and when it looks for itself the first will do: that
   scan ends at the first cell a channel's looks make one believe. */
enum lte_scan_purpose {
    LTE_SCAN_FOR_REFERENCE,
    LTE_SCAN_FOR_CARRIERS,
    LTE_SCAN_FOR_OPERATORS
};

enum lte_scan_phase {
    LTE_SCAN_IDLE,              /* never begun, stopped or over */
    LTE_SCAN_SWEEP,
    LTE_SCAN_CONFIRM,
    LTE_SCAN_WHOSE
};

struct lte_scan_session {
    enum lte_scan_phase phase;
    enum lte_scan_purpose purpose;
    const struct lte_band *band;
    int candidate;              /* channels walked; where the sweep is */
    int total;
    int entry;                  /* the row a later pass is on */
    double step_started;
    double last_ran;            /* it is held still while its tab is not up */
    int settled;
    struct lte_scan_looks looks;    /* what this channel has said so far */
    struct lte_found_cell found[LTE_SCAN_MAX_FOUND];
    int found_count;
    int selected;               /* the row the reader picked, -1 for none */
    /* How many the confirmation pass began with and any listed beside them
       since. The list shortens as entries fail, so a caption cannot work it
       out afterwards. */
    int confirm_total;
    int confirm_dropped;
    /* Why it ended early, as a sentence; empty when it did not, or when it was
       only stopped. */
    char problem[128];
};

/* One block, and where the receiver was for it. */
struct lte_scan_block {
    const float *i_samples;
    const float *q_samples;
    size_t pair_count;
    double sample_rate;
    float full_scale;
    hertz centre_hz;
    struct lte_remainder *room;     /* to take a cell out of the block in */
};

/* What the adapter is to do now. At most one of the first three. */
struct lte_scan_event {
    hertz retune_hz;     /* 0 for none; answer with _tuned() or _refused() */
    int give_back;          /* the whole-cell rate goes back; asked again until
                               it has */
    int read_sib1;          /* this block, or its absence, is the SIB1 read's */
    int confirmed;          /* the confirmation pass is over */
    int finished;           /* the whole scan is, by itself */
};

/* Nothing found and nothing picked. */
void lte_scan_session_clear(struct lte_scan_session *s);

/* Begin on `band`, which forgets what the last scan found. */
void lte_scan_session_begin(struct lte_scan_session *s,
                            const struct lte_band *band,
                            enum lte_scan_purpose purpose, double now,
                            struct lte_scan_event *out);

/*
 * What came of asking for a tuning. A refusal passes over a cell the last pass
 * would have asked, which may be another tuning wanted, and ends the scan in
 * the passes before it: those say what is on the air, and a list with a hole in
 * it would read as an absence.
 */
void lte_scan_session_tuned(struct lte_scan_session *s,
                            struct lte_sib1_session *sib1, double now);
void lte_scan_session_refused(struct lte_scan_session *s, const char *why,
                              struct lte_scan_event *out);

/*
 * Called all the time and not only for a block, since most of a scan is spent
 * waiting for the tuner. `block` is NULL when none has come. `sib1` is the
 * view's read, which only a scan for operators uses; any other may have NULL.
 */
void lte_scan_session_tick(struct lte_scan_session *s,
                           const struct lte_scan_block *block,
                           struct lte_sib1_session *sib1, double now,
                           struct lte_scan_event *out);

/* Stop where it is. What was found stays. */
void lte_scan_session_stop(struct lte_scan_session *s);

/* Put the answer the view has just read for itself in the list as well. */
void lte_scan_session_keep_answer(struct lte_scan_session *s,
                                  const struct lte_sib1_session *sib1);

static inline int lte_scan_session_running(const struct lte_scan_session *s) {
    return s->phase != LTE_SCAN_IDLE;
}

#endif
