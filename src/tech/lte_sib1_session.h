#ifndef LTE_SIB1_SESSION_H
#define LTE_SIB1_SESSION_H

#include <stddef.h>
#include <stdint.h>

#include "core/hertz.h"
#include "tech/lte_dsp.h"
#include "tech/lte_mib.h"
#include "tech/lte_sib1.h"
#include "tech/lte_sib1_message.h"
#include "tech/lte_si_message.h"

/*
 * One read of System Information Block 1 per cell, and the sample rate it
 * takes (ADR-0030).
 *
 * The narrow chain finds a cell and believes its Master Information Block.
 * This then says what rate the receiver should borrow, tries each block until
 * one passes its parity or the time runs out, and says when to give the rate
 * back. **It does not touch the receiver**: it says what it wants and is told
 * what happened, as survey_session.h does, so every transition can be checked
 * without one.
 *
 * Once SIB1 is read the same borrowing goes on for what the cell says about 5G,
 * in System Information Blocks 2 and 24, when it lists them. One time limit
 * covers all three.
 *
 * What came of it is kept **per identity**, not for the last cell seen. One
 * carrier can hold two cells that the search alternates between, and
 * forgetting at each change would borrow the rate again every few blocks.
 */

/*
 * How long a borrowed rate may go on without an answer. Of 729 live reads on
 * the B210, the 678 at 4 dB of RS-SINR or better took 0.2 s at most. At about
 * 3 dB, 51 took 0.5 s in the middle and 3.2 at worst. Below that most of a
 * minute's attempts read nothing, and waiting longer only keeps the
 * measurements stopped (.scratch/lte-sib1/issues/06).
 */
#define LTE_SIB1_LIMIT_SECONDS 4.0

/* What the last block of a read is given beyond that. */
#define LTE_SIB1_GRACE_SECONDS 1.0

/* The one being read, and the others there may be. */
#define LTE_SIB1_CELLS (LTE_SIB1_OTHERS + 1)

enum lte_sib1_outcome {
    LTE_SIB1_WAITING,        /* not answered yet */
    LTE_SIB1_ANSWERED,
    LTE_SIB1_OUT_OF_REACH,   /* the source cannot sample the whole cell */
    LTE_SIB1_REFUSED,        /* it can, and would not move */
    LTE_SIB1_TIMED_OUT
};

struct lte_sib1_cell {
    struct lte_control_config cell;
    enum lte_sib1_outcome outcome;
    struct lte_sib1_message message;    /* when answered */
    uint32_t rate_needed_hz;
    uint32_t rate_reach_hz;             /* the source's, when out of reach */
    uint64_t blocks_tried;
    uint64_t parity_failures;
    int copies;                         /* added up to read it */
    double seconds;                     /* spent on it */
    struct lte_says_nr nr;              /* and about 5G */
    struct lte_si_clock clock;          /* where its other messages are */
};

struct lte_sib1_session {
    hertz frequency_hz;              /* the carrier all of this is about */
    int count;
    struct lte_sib1_cell cells[LTE_SIB1_CELLS];     /* oldest first */
    int have_current;                   /* the cell last seen is cells[current] */
    int current;
    double frequency_offset_hz;
    int extended_cp;                    /* and so cannot be read here */

    int borrowed;
    double borrowed_at;
    struct lte_sib1_combine combine;    /* of the current cell */
};

void lte_sib1_session_reset(struct lte_sib1_session *s);

/* Whether a tuning is still on that carrier. A receiver reads the same request
   back a hertz or two apart at two sample rates. */
int lte_sib1_session_on_carrier(const struct lte_sib1_session *s,
                                hertz frequency_hz);

/* The narrow chain found a cell at this tuning. `mib` is its broadcast when
   this block confirmed one, NULL otherwise. Another tuning forgets every cell. */
void lte_sib1_session_observe(struct lte_sib1_session *s, hertz frequency_hz,
                              const struct lte_cell *cell,
                              const struct lte_mib *mib);

/* Another cell of that carrier, whose broadcast has been believed. It does not
   become the current one: it is what the current one may be under. */
void lte_sib1_session_know(struct lte_sib1_session *s, hertz frequency_hz,
                           const struct lte_cell *cell,
                           const struct lte_mib *mib);

/* Whether there is still something to read of a cell. */
static inline int lte_sib1_cell_open(const struct lte_sib1_cell *c) {
    return c->outcome == LTE_SIB1_WAITING ||
           c->nr.offer_state == LTE_SI_READING ||
           c->nr.list_state == LTE_SI_READING;
}

/* What is known of the cell with this identity, or NULL. */
const struct lte_sib1_cell *
lte_sib1_session_cell(const struct lte_sib1_session *s, int pci);

/* A cell found in a block, and its broadcast or NULL as above. */
struct lte_sib1_sighting {
    const struct lte_cell *cell;
    const struct lte_mib *mib;
};

/*
 * Every cell one block held. The one left current is the one being read, then
 * the first still waiting for its answer, and otherwise the first: a carrier's
 * strongest cell would keep the others from ever being asked.
 */
void lte_sib1_session_observe_all(struct lte_sib1_session *s,
                                  hertz frequency_hz,
                                  const struct lte_sib1_sighting *seen,
                                  int count);

/* The cell last seen, once its broadcast has been believed; NULL before. */
const struct lte_sib1_cell *
lte_sib1_session_current(const struct lte_sib1_session *s);

/*
 * The rate to borrow now, or 0 for none. `reach_hz` is the fastest the source
 * samples; a cell needing more is marked so here, once.
 */
uint32_t lte_sib1_session_wants(struct lte_sib1_session *s,
                                uint32_t sample_rate_hz, uint32_t reach_hz);

/* What came of asking: the receiver moved, or would not. */
void lte_sib1_session_borrowed(struct lte_sib1_session *s, double now);
void lte_sib1_session_refused(struct lte_sib1_session *s);

/*
 * Try a block. Returns 1 only for the one that gave SIB1. A rate that
 * does not cover the cell is not a try. `now` is what the time limit is
 * measured on while the rate is borrowed; with nothing borrowed it is the
 * signal tried that counts, since a recording can be read at any speed.
 */
int lte_sib1_session_feed(struct lte_sib1_session *s,
                          const struct lte_sib1_samples *in, double now,
                          struct lte_sib1_work *work);

/* Whether the whole-cell rate is being held for this. */
static inline int
lte_sib1_session_borrowing(const struct lte_sib1_session *s) {
    return s->borrowed;
}

/* Whether the borrowed rate has served its purpose. */
int lte_sib1_session_done(const struct lte_sib1_session *s);

/*
 * Whether a borrowed rate has gone past its limit with no block to say so: the
 * limit is otherwise looked at when a block is tried, and a stream that stopped
 * brings none. A read cut short by it is timed out. True again every
 * LTE_SIB1_GRACE_SECONDS until the rate goes back.
 */
int lte_sib1_session_overdue(struct lte_sib1_session *s, double now);

/* Give up on what is still open of the current cell after its SIB1. */
void lte_sib1_session_stop(struct lte_sib1_session *s);

/* The rate went back. A read cut short is asked for again. */
void lte_sib1_session_returned(struct lte_sib1_session *s);

/* Forget the current cell's answer, so that it is read again. */
void lte_sib1_session_again(struct lte_sib1_session *s);

/* An outcome as one word, for a report a script reads. */
const char *lte_sib1_outcome_name(enum lte_sib1_outcome outcome);

/* What there is instead of an answer, as a sentence; empty when there is one
   or when no cell's broadcast has been believed. */
void lte_sib1_session_status(const struct lte_sib1_session *s, char *out,
                             size_t cap);

#endif
