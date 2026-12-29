#ifndef LTE_SCAN_H
#define LTE_SCAN_H

#include "tech/lte_dsp.h"

/*
 * The LTE band scan's arithmetic: which channels to try, and in what order.
 *
 * Plain integers, no receiver (ADR-0012), checked by tests/lte_scan_test.c.
 *
 * The order is the whole content of this file, and it exists because of a
 * constraint the GSM scan does not have. That scan measures ten channels from
 * one tuning, because its channels are 200 kHz apart and a 2 MHz window covers
 * ten of them at once. LTE cannot: the primary sequence is found by a
 * correlation in the time domain, which a frequency error smears -- past about
 * five kilohertz the correlation is gone -- so the receiver has to be tuned to
 * within a few kHz of the carrier's own centre. The raster is 100 kHz, so
 * covering a band means tuning to every one of its channels, three hundred of
 * them for band 20, at about a fifth of a second each.
 *
 * So the order is chosen to put the likely answers first. Operators are
 * allocated blocks from a band edge and centre their carriers in them, which
 * in practice lands them on whole megahertz: the three live band 20 carriers
 * here sit at 796, 806 and 816 MHz. A scan that tries every whole megahertz
 * first is done in thirty tunings rather than three hundred, and a reader
 * watching the list fill can stop it there. Left alone it still walks the
 * whole raster, so a carrier on an odd centre is found, just later.
 *
 * Every channel appears exactly once. That is the property worth checking:
 * an order that skipped one would leave a cell permanently invisible, and
 * nothing about the scan would say so.
 */

/* How long a tuning is given before its samples are believed. The receiver
   needs a moment to settle and the pipeline holds samples from the previous
   channel. */
#define LTE_SCAN_SETTLE_SECONDS 0.20
/* And how long one look takes: a sample block at 1.92 MS/s is 68 ms and holds
   seven frames, which is more than a cell search needs. */
#define LTE_SCAN_PROBE_SECONDS 0.12

/*
 * How many looks a channel gets, and how many must agree.
 *
 * A scan is three hundred independent chances to be wrong, and a gate set for
 * "is there a cell in front of me" is far too loose for that: the first live
 * band 20 scan reported five cells, and three of them were on frequencies no
 * carrier is centred on, with margins just over the threshold. Meanwhile a
 * genuine carrier at 806 MHz was missed, because it only yields a cell in
 * about half its blocks and the scan happened to look at the other half.
 *
 * Both are fixed by looking more than once and believing an identity only
 * when it repeats. Noise clearing the gate twice is not the problem -- noise
 * clearing it twice *with the same identity out of five hundred and four* is,
 * and that does not happen. A weak cell, on the other hand, says the same
 * thing every time it says anything.
 *
 * A channel with nothing on it costs the minimum; only a channel that has
 * already shown something is looked at again, so the extra looks are spent
 * where they decide something.
 */
#define LTE_SCAN_MIN_LOOKS 3
#define LTE_SCAN_MAX_LOOKS 5
#define LTE_SCAN_CONFIRMATIONS 2

/*
 * Why the minimum is three and not two.
 *
 * A channel is only looked at again once it has said something, so the
 * minimum is what a *silent* channel costs -- and a cell that yields an
 * identity in about half its blocks is silent through two looks a quarter of
 * the time. That is not hypothetical: the live band 20 carrier at 816 MHz
 * does exactly this, and a scan that finds it four times in five is a scan
 * whose empty result means nothing. A third look takes the miss to an eighth
 * and costs one probe on every channel -- about thirty-six seconds on band
 * 20's three hundred, against a sweep that already runs for two minutes.
 *
 * Going further is the wrong way to spend the time. A fourth look would buy
 * a sixteenth for another thirty-six seconds, where the confirmation pass
 * below buys more certainty than that for four.
 */

/*
 * The confirmation pass.
 *
 * The sweep's job is to miss nothing, so its gate is loose enough that some
 * of what it lists is not real -- a repeatable artefact clears "the same
 * identity twice" exactly as a weak cell does, because repeatability is the
 * one thing an artefact has. The sweep cannot afford to ask harder: every
 * extra look it takes is paid three hundred times over.
 *
 * A pass at the end can, because by then there are only the few entries the
 * sweep listed. Each is revisited and asked five more times, and keeps its
 * place only if the identity it was listed under comes back at least twice.
 * For a handful of cells that is about four seconds -- the cheapest certainty
 * in the whole scan, and the reason the sweep is allowed to stay generous.
 */
#define LTE_SCAN_CONFIRM_LOOKS 5
#define LTE_SCAN_CONFIRM_AGREE 2

/* Whether a revisited entry keeps its place. */
static inline int lte_scan_confirmed(int agreements) {
    return agreements >= LTE_SCAN_CONFIRM_AGREE;
}

/* The passes, in channels: a whole megahertz, then every half, then the rest
   of the 100 kHz raster. */
#define LTE_SCAN_COARSE_STEP 10
#define LTE_SCAN_MEDIUM_STEP 5

/*
 * How close two entries in the scan list may be before they are the same
 * carrier seen twice.
 *
 * 1.4 MHz is the narrowest carrier the standard allows, so two real ones are
 * never nearer than that. Anything closer is the same one found from beside
 * it -- which happens for the same reason the timing needed re-finding: a
 * Zadoff-Chu correlation trades frequency error against timing error, so a
 * strong cell's primary sequence still peaks a few hundred kilohertz off its
 * own centre, at the wrong time, with whatever identity the secondary
 * sequence then makes of the wrong subcarriers. A live band 20 scan listed
 * three such ghosts around one real carrier.
 */
#define LTE_SCAN_MIN_CARRIER_GAP_HZ 1400000.0

/* Whether two tunings are too close to be different carriers. */
static inline int lte_scan_same_carrier(double a_hz, double b_hz) {
    double gap = a_hz - b_hz;
    if (gap < 0.0)
        gap = -gap;
    return gap < LTE_SCAN_MIN_CARRIER_GAP_HZ;
}

/* How many cells a scan will remember. More than any band holds in practice;
   the list is what the reader picks from, not a database. */
#define LTE_SCAN_MAX_FOUND 24

/*
 * One entry in that list: where it was found, what it said, and how well.
 *
 * It lives here rather than in app.h so that the arithmetic over a list of
 * them -- dropping a rejected entry and keeping the rest in order -- is
 * reachable by a check (ADR-0012). The view owns the list; this owns what may
 * be done to it.
 */
struct lte_found_cell {
    unsigned int earfcn;
    uint32_t frequency_hz;
    int pci;
    float pss;
    float sss_margin;
    int read;                   /* its own broadcast has been read */
};

/* Whether `a` is the better account of a carrier than `b`. A broadcast that
   reads is scrambled with the identity, so it settles what a correlation can
   only suggest. */
static inline int lte_scan_better(const struct lte_found_cell *a,
                                  const struct lte_found_cell *b) {
    if (a->read != b->read)
        return a->read;
    return a->pss > b->pss;
}

/*
 * What one channel has said so far, over its looks.
 *
 * Every identity is counted on its own. Until 2026-12-29 only the last one
 * was, and another in between began the count again, so two cells taking turns
 * on one carrier could keep each other off the list for ever.
 */
#define LTE_SCAN_IDENTITIES 8
struct lte_scan_channel {
    int looks;
    int count;
    struct {
        struct lte_cell cell;   /* the last sighting */
        int seen;
        int read;
    } identity[LTE_SCAN_IDENTITIES];
};

static inline void lte_scan_channel_clear(struct lte_scan_channel *channel) {
    channel->looks = 0;
    channel->count = 0;
}

/* One cell of the look being taken, and whether its broadcast read. */
static inline void lte_scan_channel_saw(struct lte_scan_channel *channel,
                                        const struct lte_cell *cell,
                                        int read) {
    int i;

    for (i = 0; i < channel->count; i++)
        if (channel->identity[i].cell.pci == cell->pci)
            break;
    if (i == LTE_SCAN_IDENTITIES)
        return;
    if (i == channel->count) {
        channel->count++;
        channel->identity[i].seen = 0;
        channel->identity[i].read = 0;
    }
    channel->identity[i].cell = *cell;
    channel->identity[i].seen++;
    channel->identity[i].read += read ? 1 : 0;
}

/* The identity to believe: one that has read, or else the one seen most, if
   that is often enough. -1 when there is none. */
static inline int lte_scan_channel_best(
        const struct lte_scan_channel *channel) {
    int best = -1, i;

    for (i = 0; i < channel->count; i++)
        if (best < 0 ||
            channel->identity[i].read > channel->identity[best].read ||
            (channel->identity[i].read == channel->identity[best].read &&
             channel->identity[i].seen > channel->identity[best].seen))
            best = i;
    if (best >= 0 && !channel->identity[best].read &&
        channel->identity[best].seen < LTE_SCAN_CONFIRMATIONS)
        best = -1;
    return best;
}

/* Whether another look could change the answer: not once something has read,
   and a channel that has said nothing gets the fewest. */
static inline int lte_scan_channel_wants_more(
        const struct lte_scan_channel *channel) {
    int best = lte_scan_channel_best(channel);

    if (best >= 0 && channel->identity[best].read)
        return 0;
    return channel->looks < (channel->count ? LTE_SCAN_MAX_LOOKS
                                            : LTE_SCAN_MIN_LOOKS);
}

/*
 * What the confirmation pass makes of an entry, from what its channel says when
 * asked again.
 *
 * Another cell that reads takes the place of an entry that never has: the
 * search can list a shadow of the cell that is there, and the shadow repeats.
 * It also takes the place of one that has read and does not come back. EARFCN
 * 6400 carries PCI 190 and, for a few blocks in a hundred, 402; a sweep that
 * happened on 402 would otherwise lose the carrier. `*identity` is then the one
 * to list.
 */
enum lte_scan_verdict {
    LTE_SCAN_ASK_AGAIN,
    LTE_SCAN_KEEP,
    LTE_SCAN_REPLACE,
    LTE_SCAN_DROP
};
static inline enum lte_scan_verdict lte_scan_confirm(
        const struct lte_scan_channel *channel,
        const struct lte_found_cell *entry, int *identity) {
    int best = lte_scan_channel_best(channel), seen = 0, last, i;

    last = channel->looks >= LTE_SCAN_CONFIRM_LOOKS;
    for (i = 0; i < channel->count; i++) {
        if (channel->identity[i].cell.pci != entry->pci)
            continue;
        if (channel->identity[i].read)
            return LTE_SCAN_KEEP;
        seen = channel->identity[i].seen;
    }
    if (best >= 0 && channel->identity[best].read &&
        (!entry->read || (last && !lte_scan_confirmed(seen)))) {
        *identity = best;
        return LTE_SCAN_REPLACE;
    }
    if (!last)
        return LTE_SCAN_ASK_AGAIN;
    return lte_scan_confirmed(seen) ? LTE_SCAN_KEEP : LTE_SCAN_DROP;
}

/*
 * Drop entry `index`, keep the rest in their order, and return the new count.
 *
 * Two callers: the confirmation pass, removing an entry that did not come
 * back, and the sweep, replacing a ghost with the carrier it was a ghost of.
 * They had the same four lines written twice, and one of them also has to fix
 * up the selected row, which is how they would have drifted apart.
 */
static inline int lte_scan_remove(struct lte_found_cell *found, int count,
                                  int index) {
    int i;
    if (!found || index < 0 || index >= count)
        return count;
    for (i = index; i < count - 1; i++)
        found[i] = found[i + 1];
    return count - 1;
}

/* How many channels a band holds. */
static inline int lte_scan_count(const struct lte_band *band) {
    if (!band)
        return 0;
    return (int)(band->earfcn_high - band->earfcn_low) + 1;
}

/*
 * The `index`-th channel a scan of this band should try, as an EARFCN, or 0
 * when `index` is past the end.
 *
 * Pass 1 is every tenth channel from the band's first, pass 2 every tenth
 * offset by five, and pass 3 everything neither reached, in order. Between
 * them they name each channel once.
 */
static inline unsigned int lte_scan_candidate(const struct lte_band *band,
                                              int index) {
    int count, coarse, medium, offset;
    if (!band || index < 0)
        return 0;
    count = lte_scan_count(band);
    if (index >= count)
        return 0;

    /* Pass 1: 0, 10, 20, ... */
    coarse = (count + LTE_SCAN_COARSE_STEP - 1) / LTE_SCAN_COARSE_STEP;
    if (index < coarse)
        return band->earfcn_low +
               (unsigned int)(index * LTE_SCAN_COARSE_STEP);

    /* Pass 2: 5, 15, 25, ... */
    index -= coarse;
    medium = (count - LTE_SCAN_MEDIUM_STEP + LTE_SCAN_COARSE_STEP - 1) /
             LTE_SCAN_COARSE_STEP;
    if (medium < 0)
        medium = 0;
    if (index < medium)
        return band->earfcn_low +
               (unsigned int)(LTE_SCAN_MEDIUM_STEP +
                              index * LTE_SCAN_COARSE_STEP);

    /* Pass 3: everything whose offset from the band's first channel is not a
       multiple of five, in order. */
    index -= medium;
    for (offset = 0; offset < count; offset++) {
        if (offset % LTE_SCAN_MEDIUM_STEP == 0)
            continue;
        if (index == 0)
            return band->earfcn_low + (unsigned int)offset;
        index--;
    }
    return 0;
}

/* Roughly how long a whole scan of this band takes, in seconds, so the view
   can say so before anyone starts one. */
static inline double lte_scan_seconds(const struct lte_band *band) {
    return (double)lte_scan_count(band) *
           (LTE_SCAN_SETTLE_SECONDS +
            LTE_SCAN_MIN_LOOKS * LTE_SCAN_PROBE_SECONDS);
}

/*
 * What the confirmation pass adds, once the sweep has found this many. Unlike
 * the sweep it cannot be quoted before starting, because nobody knows yet how
 * many entries there will be to revisit -- which is why the view reports it
 * only while it is happening.
 */
static inline double lte_scan_confirm_seconds(int found_count) {
    if (found_count <= 0)
        return 0.0;
    return (double)found_count *
           (LTE_SCAN_SETTLE_SECONDS +
            LTE_SCAN_CONFIRM_LOOKS * LTE_SCAN_PROBE_SECONDS);
}

/* And how long the first pass takes, which is the number that matters: it is
   when the list stops filling for most bands. */
static inline double lte_scan_first_pass_seconds(const struct lte_band *band) {
    int coarse = (lte_scan_count(band) + LTE_SCAN_COARSE_STEP - 1) /
                 LTE_SCAN_COARSE_STEP;
    return (double)coarse * (LTE_SCAN_SETTLE_SECONDS +
                            LTE_SCAN_MIN_LOOKS * LTE_SCAN_PROBE_SECONDS);
}

#endif
