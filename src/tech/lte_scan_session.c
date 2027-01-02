/*
 * The LTE band scan's sequence. lte_scan.h has the rules it goes by.
 */

#include <stdio.h>
#include <string.h>

#include "tech/lte_scan_session.h"
#include "core/hertz.h"

void lte_scan_session_clear(struct lte_scan_session *s) {
    memset(s, 0, sizeof(*s));
    s->selected = -1;
}

void lte_scan_session_stop(struct lte_scan_session *s) {
    s->phase = LTE_SCAN_IDLE;
}

static hertz step_hz(const struct lte_scan_session *s) {
    hertz hz = 0;

    if (s->phase != LTE_SCAN_SWEEP)
        return s->found[s->entry].frequency_hz;
    lte_earfcn_downlink_hz(lte_scan_candidate(s->band, s->candidate), &hz);
    return hz;
}

static void want_tuning(struct lte_scan_session *s,
                        struct lte_scan_event *out) {
    out->retune_hz = step_hz(s);
}

/* Every pass is over. A cell may have read for the first time in the last. */
static void finish(struct lte_scan_session *s, struct lte_scan_event *out) {
    s->phase = LTE_SCAN_IDLE;
    lte_scan_sort(s->found, s->found_count);
    out->finished = 1;
}

/* On to row `entry` of this pass, or to the end of the scan. */
static void ask_entry(struct lte_scan_session *s, int entry,
                      struct lte_scan_event *out) {
    s->entry = entry;
    if (entry < s->found_count)
        want_tuning(s, out);
    else
        finish(s, out);
}

void lte_scan_session_begin(struct lte_scan_session *s,
                            const struct lte_band *band,
                            enum lte_scan_purpose purpose, double now,
                            struct lte_scan_event *out) {
    memset(out, 0, sizeof(*out));
    lte_scan_session_clear(s);
    s->phase = LTE_SCAN_SWEEP;
    s->purpose = purpose;
    s->band = band;
    s->total = lte_scan_count(band);
    s->last_ran = now;
    want_tuning(s, out);
}

void lte_scan_session_tuned(struct lte_scan_session *s,
                            struct lte_sib1_session *sib1, double now) {
    s->step_started = s->last_ran = now;
    s->settled = 0;
    lte_scan_looks_clear(&s->looks);
    if (s->phase == LTE_SCAN_WHOSE)
        lte_sib1_session_reset(sib1);
}

void lte_scan_session_refused(struct lte_scan_session *s, const char *why,
                              struct lte_scan_event *out) {
    memset(out, 0, sizeof(*out));
    if (s->phase == LTE_SCAN_WHOSE) {
        s->found[s->entry].whose = LTE_WHOSE_REFUSED;
        ask_entry(s, s->entry + 1, out);
    } else if (s->phase != LTE_SCAN_IDLE) {
        /* It cannot go on from here, and the list is kept as far as it got. */
        snprintf(s->problem, sizeof(s->problem),
                 "The receiver would not tune to %.1f MHz: %.80s",
                 step_hz(s) / 1e6, why && why[0] ? why : "no reason given");
        s->phase = LTE_SCAN_IDLE;
    }
}

/* A sighting as the list holds it. */
static struct lte_found_cell found_cell(unsigned int earfcn,
                                        hertz frequency_hz,
                                        const struct lte_cell *cell,
                                        int read) {
    struct lte_found_cell entry;

    memset(&entry, 0, sizeof(entry));
    entry.earfcn = earfcn;
    entry.frequency_hz = frequency_hz;
    entry.pci = cell->pci;
    entry.pss = cell->pss_correlation;
    entry.sss_margin = cell->sss_correlation - cell->sss_runner_up;
    entry.read = read;
    return entry;
}

static int long_enough(const struct lte_scan_block *block) {
    return block &&
           block->pair_count >= LTE_HALF_FRAME_SAMPLES + LTE_FFT_SIZE;
}

/* One look at the channel tuned to: every cell the block holds, and whether
   its broadcast reads. `under` is whether to look under those that do. */
static int look(struct lte_scan_session *s, const struct lte_scan_block *block,
                int under, struct lte_cell_read cells[LTE_CELLS_READ_MAX]) {
    s->looks.taken++;
    return lte_cells_read(block->i_samples, block->q_samples,
                          block->pair_count, block->sample_rate,
                          block->full_scale, under ? block->room : NULL, cells);
}

static void look_and_count(struct lte_scan_session *s,
                           const struct lte_scan_block *block, int under) {
    struct lte_cell_read cells[LTE_CELLS_READ_MAX];
    int count = look(s, block, under, cells), i;

    for (i = 0; i < count; i++)
        lte_scan_looks_saw(&s->looks, &cells[i].cell, cells[i].read);
}

/* Whether a step whose blocks are not coming has had its time. */
static int waited_for(const struct lte_scan_session *s, int looks, double now) {
    return now - s->step_started >= looks * LTE_SCAN_PROBE_SECONDS + 1.0;
}

static void sweep_tick(struct lte_scan_session *s,
                       const struct lte_scan_block *block, double now,
                       struct lte_scan_event *out) {
    if (long_enough(block)) {
        int best;

        look_and_count(s, block, 0);
        if (lte_scan_looks_want_more(&s->looks))
            return;
        best = lte_scan_looks_best(&s->looks);
        if (best >= 0) {
            struct lte_found_cell entry = found_cell(
                lte_scan_candidate(s->band, s->candidate), step_hz(s),
                &s->looks.identity[best].cell,
                s->looks.identity[best].read > 0);

            s->found_count = lte_scan_add(s->found, s->found_count, &entry);
            if (s->purpose == LTE_SCAN_FOR_REFERENCE) {
                finish(s, out);
                return;
            }
        }
    } else if (!waited_for(s, LTE_SCAN_MAX_LOOKS, now)) {
        return;
    }

    if (++s->candidate < s->total) {
        want_tuning(s, out);
        return;
    }
    /* The band is walked. Now ask the few it listed to say it again: seconds
       against the minutes already spent, and the only part of the scan that
       can take an entry away. */
    if (s->found_count)
        s->phase = LTE_SCAN_CONFIRM;
    s->confirm_total = s->found_count;
    ask_entry(s, 0, out);
}

/* The other cells of the carrier just confirmed, row `index`, whose broadcast
   read as well. They need no pass of their own. How many were listed. */
static int list_beside(struct lte_scan_session *s, int index) {
    int began_with = s->found_count, i;

    for (i = 0; i < s->looks.count; i++) {
        struct lte_found_cell beside;

        if (s->looks.identity[i].read < LTE_SCAN_BESIDE_READS)
            continue;
        beside = found_cell(s->found[index].earfcn,
                            s->found[index].frequency_hz,
                            &s->looks.identity[i].cell, 1);
        s->found_count = lte_scan_add_beside(s->found, s->found_count, index,
                                             &beside);
    }
    return s->found_count - began_with;
}

/*
 * The confirmation pass: revisit one listed cell and ask it again.
 *
 * The sweep has to be generous, because it gets one chance at each of three
 * hundred channels and an entry it never lists can never be recovered. That
 * generosity is what lets a repeatable artefact onto the list: clearing the
 * gate twice with the same identity is exactly what a weak cell does, and
 * repeatability is the one property an artefact shares with it.
 *
 * What separates them is how they behave when asked properly. By the end of
 * the sweep there are a handful of entries rather than three hundred
 * channels, so each can afford five more looks -- and an entry that cannot
 * produce the identity it was listed under twice in five, or its broadcast
 * once, loses its place. lte_scan_confirm() is the rule. A scan that says whose
 * each cell is goes on to twenty, for what else is on the carrier.
 */
static void confirm_tick(struct lte_scan_session *s,
                         const struct lte_scan_block *block, double now,
                         struct lte_scan_event *out) {
    struct lte_found_cell *entry = &s->found[s->entry];
    int beside = s->purpose == LTE_SCAN_FOR_OPERATORS;
    int looks = beside ? LTE_SCAN_BESIDE_LOOKS : LTE_SCAN_CONFIRM_LOOKS;
    int looked = long_enough(block), other = 0;
    int next = s->entry;
    enum lte_scan_verdict verdict;

    if (looked)
        look_and_count(s, block, beside);
    else if (!waited_for(s, looks, now))
        return;

    /* Asked at every look: an entry kept because it repeats still gives way
       when another cell reads. */
    verdict = lte_scan_confirm(&s->looks, entry, &other);
    if (verdict == LTE_SCAN_REPLACE)
        *entry = found_cell(entry->earfcn, entry->frequency_hz,
                            &s->looks.identity[other].cell, 1);
    if (looked && (verdict == LTE_SCAN_ASK_AGAIN ||
                   (beside && verdict != LTE_SCAN_DROP &&
                    s->looks.taken < looks)))
        return;

    if (verdict == LTE_SCAN_KEEP || verdict == LTE_SCAN_REPLACE) {
        int listed = beside ? list_beside(s, s->entry) : 0;

        s->confirm_total += listed;
        next += 1 + listed;
    } else {
        /* Whatever followed moves into this row, so the next is this one. */
        s->found_count = lte_scan_remove(s->found, s->found_count, s->entry);
        s->confirm_dropped++;
    }
    if (next >= s->found_count) {
        out->confirmed = 1;
        /* What was read or replaced here may belong higher now, and a scan
           stopped in the last pass keeps the order it has. */
        lte_scan_sort(s->found, s->found_count);
        if (beside && s->found_count) {
            s->phase = LTE_SCAN_WHOSE;
            next = 0;
        }
    }
    ask_entry(s, next, out);
}

/* The read's account of this row's cell, once its broadcast has read. */
static const struct lte_sib1_cell *account_of(
        const struct lte_sib1_session *sib1, const struct lte_found_cell *e) {
    const struct lte_sib1_cell *cell = lte_sib1_session_current(sib1);

    return cell && cell->cell.pci == e->pci ? cell : NULL;
}

/*
 * Find the row's cell in this block and read its broadcast, which says how
 * wide the cell is. The others that read go to the SIB1 read too, and before
 * it: a stronger one has to be known to be taken out of this one's message.
 */
static void look_for_broadcast(struct lte_scan_session *s,
                               const struct lte_scan_block *block,
                               struct lte_sib1_session *sib1) {
    struct lte_found_cell *entry = &s->found[s->entry];
    struct lte_cell_read cells[LTE_CELLS_READ_MAX];
    int count = look(s, block, 1, cells), i, wanted;

    for (wanted = 0; wanted < count && (cells[wanted].cell.pci != entry->pci ||
                                        !cells[wanted].read); wanted++)
        ;
    if (wanted == count)
        return;
    entry->read = 1;
    for (i = 0; i < count; i++)
        if (i != wanted && cells[i].read)
            lte_sib1_session_observe(sib1, block->centre_hz, &cells[i].cell,
                                     &cells[i].mib);
    lte_sib1_session_observe(sib1, block->centre_hz, &cells[wanted].cell,
                             &cells[wanted].mib);
}

/*
 * The last pass: whose this cell is. The sweep cannot spend the whole-cell
 * rate (ADR-0030) on three hundred channels, and this has only the few that
 * held up.
 *
 * What the read has come to is looked at before the block is, since the read
 * is stepped after this returns.
 */
static void whose_tick(struct lte_scan_session *s,
                       const struct lte_scan_block *block,
                       struct lte_sib1_session *sib1, double now,
                       struct lte_scan_event *out) {
    struct lte_found_cell *entry = &s->found[s->entry];
    int late = now - s->step_started >= LTE_SCAN_WHOSE_SECONDS;
    const struct lte_sib1_cell *account;

    if (late)
        lte_sib1_session_stop(sib1);
    /* Everything else here is at the narrow rate, the next cell included. */
    if (lte_sib1_session_borrowing(sib1)) {
        if (late)
            out->give_back = 1;
        else
            out->read_sib1 = 1;
        return;
    }
    account = account_of(sib1, entry);
    entry->whose = lte_scan_whose(account, sib1->extended_cp, s->looks.taken,
                                  late, &entry->sib1);
    if (entry->whose == LTE_WHOSE_READ)
        entry->nr = account->nr;
    /* A cell heard whole at the scan's own rate borrows nothing, and may have
       more to say. */
    if (late || (entry->whose != LTE_WHOSE_UNASKED &&
                 !(entry->whose == LTE_WHOSE_READ &&
                   lte_sib1_cell_open(account)))) {
        ask_entry(s, s->entry + 1, out);
        return;
    }
    if (!account && long_enough(block))
        look_for_broadcast(s, block, sib1);
    out->read_sib1 = block && account_of(sib1, entry);
}

void lte_scan_session_tick(struct lte_scan_session *s,
                           const struct lte_scan_block *block,
                           struct lte_sib1_session *sib1, double now,
                           struct lte_scan_event *out) {
    memset(out, 0, sizeof(*out));
    if (s->phase == LTE_SCAN_IDLE)
        return;
    /* Held still, and perhaps moved. The time this step had went by with
       nobody asking, so it begins again. */
    if (now - s->last_ran >= LTE_SCAN_PAUSE_SECONDS) {
        if (s->phase == LTE_SCAN_WHOSE && lte_sib1_session_borrowing(sib1))
            out->give_back = 1;
        else
            want_tuning(s, out);
        return;
    }
    s->last_ran = now;
    if (!lte_scan_settled(&s->settled, &s->step_started, now))
        return;
    switch (s->phase) {
    case LTE_SCAN_SWEEP:   sweep_tick(s, block, now, out); break;
    case LTE_SCAN_CONFIRM: confirm_tick(s, block, now, out); break;
    case LTE_SCAN_WHOSE:   whose_tick(s, block, sib1, now, out); break;
    case LTE_SCAN_IDLE:    break;
    }
}

void lte_scan_session_keep_answer(struct lte_scan_session *s,
                                  const struct lte_sib1_session *sib1) {
    const struct lte_sib1_cell *cell = lte_sib1_session_current(sib1);
    int i;

    for (i = 0; cell && cell->outcome == LTE_SIB1_ANSWERED &&
                i < s->found_count; i++) {
        struct lte_found_cell *entry = &s->found[i];

        if (entry->pci != cell->cell.pci ||
            !lte_sib1_session_on_carrier(sib1, entry->frequency_hz))
            continue;
        entry->whose = LTE_WHOSE_READ;
        entry->sib1 = cell->message;
        lte_says_nr_keep(&entry->nr, &cell->nr);
    }
}
