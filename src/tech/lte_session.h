#ifndef LTE_SESSION_H
#define LTE_SESSION_H

#include <stddef.h>
#include <stdint.h>

#include "tech/lte_dsp.h"
#include "tech/lte_hold.h"
#include "tech/lte_mib.h"
#include "tech/lte_remove.h"
#include "tech/lte_stats.h"

/*
 * An LTE decode, block by block, with no receiver.
 *
 * `.scratch/deepening/issues/02-decode-sessions.md`, third and largest. What
 * moved here is one block's whole answer: the cell search, the reference
 * power, the port coherence, the channel shape, the run's statistics, and the
 * rule that decides when a broadcast message is believed.
 *
 * **That last one is why this is worth a module.** Sixteen bits of parity
 * sound decisive until you count the attempts: four scrambling offsets against
 * three masks, for each of three antenna-port hypotheses, is thirty-six
 * chances a block and a few more when the copies are added up, and a session
 * that finds a cell nine thousand times over half an hour will see one pass by
 * chance. That is not a rare accident to
 * tolerate -- it is the *expected* number. What a real cell has and chance
 * does not is consistency, so a message counts only when a second one agrees
 * about what a cell does not change between frames: its bandwidth, its
 * acknowledgement channel and its antenna count.
 *
 * A rule like that must have one implementation. `run_headless`'s
 * `--lte-chain` branch still counts differently on purpose -- it is a
 * diagnostic that reports every attempt rather than a decode that latches --
 * and the ticket records that as a question rather than as duplication.
 */

/* The combining hypotheses the broadcast channel is tried under, in order.
   The message is not required to decode under the combining its own mask
   names: the combining is only a way of getting soft bits good enough, and
   which one manages that is a property of the signal. */
#define LTE_SESSION_PORT_HYPOTHESES 3
/* Held cells whose broadcast is tried in one block. A failed try is the dear
   part, and there are 68 ms. */
#define LTE_SESSION_HELD_TRIES 2

extern const int lte_session_port_hypotheses[LTE_SESSION_PORT_HYPOTHESES];

/*
 * This cell's broadcast message, out of one block: the first copy under each
 * hypothesis, and when none reads, every copy in the block added up.
 *
 * The block holds six or seven copies and this program read only the first
 * until 2026-12-29, which was enough for as long as a cell stood clear of its
 * neighbours. Where three share a frame boundary, their broadcast channels
 * land on the same elements: over one recording the first copy read in 1
 * block of the 14 that named the cell, and the copies added up in all 14
 * (.scratch/lte-operator-attribution/issues/02).
 *
 * The first copy is still tried alone because it is nearly always enough, and
 * a decode is where the time goes.
 *
 * Returns 1 with `*mib` filled and, when `ports` is not NULL, the combining it
 * read under. `trace` may be NULL.
 */
int lte_broadcast_read(const float *i_samples, const float *q_samples,
                       size_t pair_count, double sample_rate,
                       const struct lte_cell *cell, struct lte_mib *mib,
                       int *ports, struct lte_trace *trace);

/*
 * The other cells of the carrier.
 *
 * The search names one cell a block, the strongest, and one under it on the
 * same primary sequence is never named (lte_remove.h). So once in every second
 * of signal the cell that read is taken out and what is left is searched. That
 * costs about another search, too much for every block. A cell read for the
 * first time is looked for again in the next block, since it takes two.
 */
#define LTE_SESSION_LOOK_PAIRS 1920000
#define LTE_SESSION_CARRIER_CELLS 8
/* A cell not read for this long is no longer listed. */
#define LTE_SESSION_LISTED_SECONDS 30.0

struct lte_carrier_cell {
    int pci;
    struct lte_cell cell;
    struct lte_mib mib;
    double read_at;
};

struct lte_session {
    struct lte_cell cell;
    int cell_valid;
    double cell_time;

    /* 36.214's reference-signal measurements for the cell above, filled in the
       same block it was found, so the level always belongs to the identity
       beside it. Where another cell of the carrier sends its references on
       the same elements it is lte_own_reference_power's. dBFS rather than dBm
       -- see struct lte_reference_power. */
    struct lte_reference_power power;
    int power_valid;
    float port_coherence[LTE_PORT_COUNT];
    int port_coherence_valid;
    struct lte_channel_shape shape;
    int shape_valid;

    /* What each measurement has done since this cell was found. Cleared when
       the identity changes -- see lte_stats.h, where the reset is load-bearing
       because a carrier here alternates between two cells block to block. */
    struct lte_cell_stats stats;

    struct lte_mib mib;
    int mib_valid;
    int mib_pci;                /* whose it is: `cell` may be another by now */
    double mib_time;
    int mib_ports_used;         /* the combining the message decoded under */

    /* Every cell of the carrier whose broadcast has been read, so that one
       the search passes over is still found. */
    struct lte_hold hold;

    /* Every cell here whose broadcast has been believed, by identity. */
    uint32_t carrier_hz;
    int carrier_count;
    struct lte_carrier_cell carrier[LTE_SESSION_CARRIER_CELLS];
    uint64_t pairs_since_look;
    int looked;

    /* The picked cell, the only one to report, or, with `have_picked` 0,
       whichever the search names. Forgotten with the carrier. */
    int have_picked;
    int picked_pci;
    /* `cell` was measured with this one taken out. */
    int have_over;
    int over_pci;

    uint64_t blocks_seen;
    uint64_t cells_found;
    uint64_t cells_held;        /* of those, the ones the hold supplied */
    /* Two different things, and they were both called "messages" somewhere
       until this ticket. `decoded` is a broadcast whose parity passed;
       `confirmed` is one that also agreed with the pass before it. */
    uint64_t mibs_decoded;
    uint64_t mibs_confirmed;

    /*
     * Why the last block produced nothing, when it produced nothing.
     *
     * A sentence rather than a code, and deliberately: both adapters want the
     * same words, and the common answer -- the receiver is not on LTE's
     * sample grid -- is one a reader acts on. `lte_findings.h` sets the
     * precedent for a module that produces prose with its numbers attached.
     */
    char status[160];
};

/* What one block produced. */
struct lte_session_event {
    int off_grid;          /* not at 1.92 MS/s; ADR-0014 */
    int block_too_short;
    int cell_found;
    int cell_held;         /* from the hold rather than the search */
    int parity_passed;     /* a broadcast passed its parity this block */
    int message_confirmed; /* and a second one agreed, so it is believed */
};

void lte_session_reset(struct lte_session *s);

/* Report this cell of the carrier and no other, or with a negative `pci`
   whichever the search names. What was measured of the last one is dropped. */
void lte_session_pick(struct lte_session *s, uint32_t carrier_hz, int pci);

/*
 * Feed one block of centred I/Q at `sample_rate`, which must be
 * LTE_SAMPLE_RATE_HZ. `full_scale` is the converter's, for the dBFS
 * readings. `place` is where the block sits in the stream, or NULL when that is
 * not known. With it, a cell whose broadcast has been read before (lte_hold.h)
 * stands in for a search that names none, or names one that does not read.
 * `trace`, when not NULL, collects what was seen of the cell -- it costs a
 * second pass, so a caller that is not drawing passes NULL. `room` is where a
 * cell is taken out of a copy of the block; with NULL the carrier's other cells
 * are not looked for.
 *
 * Returns 1 when a cell was found, 0 otherwise, and fills `out` either way.
 */
int lte_session_feed(struct lte_session *s, const float *i_samples,
                     const float *q_samples, size_t pair_count,
                     double sample_rate, float full_scale,
                     const struct lte_place *place, double now,
                     struct lte_remainder *room, struct lte_trace *trace,
                     struct lte_session_event *out);

#endif /* LTE_SESSION_H */
