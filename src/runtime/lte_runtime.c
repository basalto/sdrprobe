/*
 * LTE's runtime: entering and leaving the view at 1.92 MS/s, the band
 * scan and its confirmation pass, and one block of cell search and broadcast
 * decode.
 *
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "runtime/app.h"
#include "runtime/debug_log.h"
#include "runtime/runtime.h"
#include "tech/lte_session.h"

int lte_on_grid(const struct app *app) {
    int factor = lte_rate_multiple((double)app->applied.sample_rate_hz);

    /* A capture of a whole cell is read through a decimated copy. A receiver
       is put on the narrow rate, which is what the measurements want. */
    if (!app->receiver_mode)
        return factor != 0;
    return factor == 1 || lte_sib1_session_borrowing(&app->lte.sib1);
}

void view_lte_defaults(struct app *app) {
    memset(&app->lte, 0, sizeof(app->lte));
    /* Band 20 is the widest coverage layer here and usually the strongest
       indoors, so it is the one a reader most likely wants first. */
    app->lte.scan.band = 1;
    app->lte.scan.selected = -1;
    /* Cell 0 is a real identity, so "nothing announced yet" cannot be zero. */
    app->lte.announced_pci = -1;
}

/*
 * Put the receiver inside the band the buttons say.
 *
 * A tuning already in the band is left alone -- someone who arrived with
 * --earfcn meant that carrier, and moving off it would be rude. Otherwise the
 * band's first channel, which is where a scan starts too, so pressing Scan
 * costs one retune fewer.
 *
 * Without this the view opens wherever the program happened to be -- 1090 MHz
 * on a default start -- with band 20 highlighted, a header reading "not on the
 * 100 kHz raster", and a cell search grinding away against the ADS-B band. The
 * GSM view has never had that problem because entering it tunes to a channel
 * or starts a scan; this is the same idea with the scan left to the operator,
 * since an LTE scan is a hundred and thirty seconds rather than ten.
 */
const struct lte_band *selected_band(const struct app *app) {
    int bands[LTE_BANDS_MAX];
    int count = view_lte_bands(app, bands);
    int index = app->lte.scan.band;

    /* A receiver that reaches no band -- a capture -- selects none, and the
       caller gets NULL rather than whatever the first row used to be. */
    if (count <= 0)
        return NULL;
    if (index < 0 || index >= count)
        index = 0;
    return lte_band_for_number(bands[index]);
}

void park_in_band(struct app *app) {
    const struct lte_band *band = selected_band(app);
    uint32_t low = 0, high = 0, first = 0;

    if (!app->receiver_mode || !band)
        return;
    if (!lte_earfcn_downlink_hz(band->earfcn_low, &low) ||
        !lte_earfcn_downlink_hz(band->earfcn_high, &high))
        return;
    if (app->applied.frequency_hz >= low && app->applied.frequency_hz <= high)
        return;
    if (lte_earfcn_downlink_hz(lte_scan_candidate(band, 0), &first))
        retune_receiver(app, first, app->applied.ppm);
}

void enter_lte(struct app *app) {
    if (!app->receiver_mode)
        return;
    if (receiver_borrow(app, &app->lte.lease_token) < 0)
        return;
    /*
     * The cell search refuses any rate but 1.92 MS/s (ADR-0014), so this view
     * borrows the rate as well as the tuning. A receiver that will not move
     * cancels the claim -- retune_receiver_at_rate() has already put both
     * halves back, so there is nothing left to return.
     */
    if (!lte_on_grid(app) &&
        retune_receiver_at_rate(app, app->applied.frequency_hz,
                                (uint32_t)LTE_SAMPLE_RATE_HZ,
                                app->applied.ppm) < 0) {
        snprintf(app->lte.session.status, sizeof(app->lte.session.status),
                 "The receiver would not move to 1.92 MS/s: %.100s",
                 app->receiver_error);
        receiver_lease_cancel(&app->lease, &app->lte.lease_token);
        return;
    }
    park_in_band(app);
}

void leave_lte(struct app *app) {
    scan_stop(app);
    /* If the rate will not go back by itself, let go of it: nothing asks again
       once this view is left, and its claim would stand in the way of the
       view's own, which puts back the rate as well. */
    if (lte_sib1_give_back(app) < 0)
        lte_sib1_let_go(app);
    /* Both halves of the snapshot: the frequency the operator was on and the
       rate they were sampling at, neither of which this view chose. */
    receiver_return(app, &app->lte.lease_token);
}

/* Tune to one channel of the scan and start its clock. */
static int scan_tune(struct app *app, unsigned int earfcn, double now) {
    uint32_t hz = 0;
    if (!lte_earfcn_downlink_hz(earfcn, &hz))
        return -1;
    if (retune_receiver(app, hz, app->applied.ppm) < 0)
        return -1;
    app->lte.scan.step_started = app->lte.scan.last_ran = now;
    app->lte.scan.settled = 0;
    lte_scan_looks_clear(&app->lte.scan.looks);
    return 0;
}

void scan_stop(struct app *app) {
    app->lte.scan.running = 0;
    if (app->lte.scan.asking_whose)
        lte_sib1_give_back(app);
    app->lte.scan.asking_whose = 0;
}

/*
 * Choosing a band abandons what the last one found: the list is this band's,
 * and leaving a neighbour's cells in it would invite tuning to a frequency
 * this scan never checked. `confirm_dropped` goes too, or the empty list would
 * be explained by the old band's second look.
 */
void lte_choose_band(struct app *app, int index) {
    scan_stop(app);
    lte_sib1_give_back(app);
    app->lte.scan.band = index;
    app->lte.scan.found_count = 0;
    app->lte.scan.selected = -1;
    app->lte.scan.confirming = 0;
    app->lte.scan.confirm_dropped = 0;
    app->lte.session.cell_valid = 0;
    app->lte.session.mib_valid = 0;
    park_in_band(app);
}

int scan_start(struct app *app, enum lte_scan_purpose purpose, double now) {
    struct lte_band_scan *scan = &app->lte.scan;
    const struct lte_band *band = selected_band(app);

    if (!app->receiver_mode || !band)
        return -1;
    lte_sib1_give_back(app);
    scan->total = lte_scan_count(band);
    scan->candidate = 0;
    scan->found_count = 0;
    scan->selected = -1;
    scan->running = 1;
    scan->confirming = 0;
    scan->purpose = purpose;
    scan->asking_whose = 0;
    scan->confirm_index = 0;
    scan->confirm_total = 0;
    scan->confirm_dropped = 0;
    app->lte.session.cell_valid = 0;
    app->lte.session.mib_valid = 0;
    if (scan_tune(app, lte_scan_candidate(band, 0), now) < 0) {
        scan->running = 0;
        return -1;
    }
    return 0;
}

int lte_scan_begin(struct app *app, int band_number,
                   enum lte_scan_purpose purpose, double now) {
    int i;
    {
    int bands[LTE_BANDS_MAX];
    int count = view_lte_bands(app, bands);
    for (i = 0; i < count; i++)
        if (bands[i] == band_number) {
            const struct lte_band *band = lte_band_for_number(band_number);
            app->lte.scan.band = i;
            debug_log_write("lte-scan", "begin band %d, %d channels, ~%.0f s",
                            band_number, lte_scan_count(band),
                            lte_scan_seconds(band));
            return scan_start(app, purpose, now);
        }
    }
    return -1;
}

int lte_scan_running(const struct app *app) {
    return app->lte.scan.running;
}

/* A sighting as the list holds it. 0 when the channel is not on the raster. */
static int found_cell(unsigned int earfcn, const struct lte_cell *cell,
                      int read, struct lte_found_cell *entry) {
    memset(entry, 0, sizeof(*entry));
    if (!lte_earfcn_downlink_hz(earfcn, &entry->frequency_hz))
        return 0;
    entry->earfcn = earfcn;
    entry->pci = cell->pci;
    entry->pss = cell->pss_correlation;
    entry->sss_margin = cell->sss_correlation - cell->sss_runner_up;
    entry->read = read;
    return 1;
}

/* lte_scan_add() is the rule for what the list takes. */
static void scan_record(struct app *app, unsigned int earfcn,
                        const struct lte_cell *cell, int read) {
    struct lte_band_scan *scan = &app->lte.scan;
    struct lte_found_cell entry;

    if (!found_cell(earfcn, cell, read, &entry))
        return;
    scan->found_count = lte_scan_add(scan->found, scan->found_count, &entry);
    if (scan->selected >= scan->found_count)
        scan->selected = -1;
}

/* Or a scan would stop looking under the cells it reads, and say nothing. */
_Static_assert(LTE_REMAINDER_PAIRS == SAMPLE_BLOCK_PAIRS,
               "a block has to fit where a cell is taken out of it");

/* One look at the channel tuned to: every cell the block holds, and whether
   its broadcast reads. `under` is whether to look under those that do. */
static void scan_look(struct app *app, int under) {
    const struct signal_frame *frame = &app->frame;
    struct lte_scan_looks *looks = &app->lte.scan.looks;
    struct lte_cell_read cells[LTE_CELLS_READ_MAX];
    int count, i;

    looks->taken++;
    count = lte_cells_read(frame->i_samples, frame->q_samples,
                           frame->pair_count,
                           (double)app->applied.sample_rate_hz,
                           app->device.full_scale,
                           under ? &app->lte.remainder : NULL, cells);
    for (i = 0; i < count; i++)
        lte_scan_looks_saw(looks, &cells[i].cell, cells[i].read);
}

/* Tune to a row of the scan's list, keeping to `pci` there, or to whichever is
   found when it is negative. */
static void show_row(struct app *app, int row, int pci) {
    struct lte_band_scan *scan = &app->lte.scan;
    if (row < 0 || row >= scan->found_count || !app->receiver_mode)
        return;
    scan->selected = row;
    lte_sib1_give_back(app);
    lte_session_pick(&app->lte.session, scan->found[row].frequency_hz, pci);
    app->lte.announced_pci = -1;
    retune_receiver(app, scan->found[row].frequency_hz, app->applied.ppm);
}

void scan_select(struct app *app, int row) {
    /* The row is a cell and not only a frequency. */
    if (row >= 0 && row < app->lte.scan.found_count)
        show_row(app, row, app->lte.scan.found[row].pci);
}

/* Show this cell of the carrier tuned to, or with a negative `pci` whichever
   the search names. The scan's row follows, where there is one. */
void lte_show_cell(struct app *app, int pci) {
    struct lte_band_scan *scan = &app->lte.scan;
    int i;

    lte_sib1_give_back(app);
    lte_session_pick(&app->lte.session, app->applied.frequency_hz, pci);
    app->lte.announced_pci = -1;
    scan->selected = -1;
    for (i = 0; i < scan->found_count; i++)
        if (scan->found[i].pci == pci &&
            scan->found[i].earfcn ==
                (unsigned int)lte_earfcn_for_hz(
                    (double)app->applied.frequency_hz))
            scan->selected = i;
}

/* Every pass is over. The strongest is what the view is left on. */
static void scan_finish(struct app *app) {
    struct lte_band_scan *scan = &app->lte.scan;
    int i, known = 0;

    for (i = 0; i < scan->found_count; i++)
        known += scan->found[i].whose == LTE_WHOSE_READ;
    if (scan->purpose == LTE_SCAN_FOR_OPERATORS && scan->found_count)
        debug_log_write("lte-scan", "%d of %d cells said whose they are",
                        known, scan->found_count);
    scan->running = 0;
    /* And a cell may have read for the first time since. */
    lte_scan_sort(scan->found, scan->found_count);
    /* Somewhere to look, and nobody has picked a cell. */
    if (scan->found_count > 0)
        show_row(app, 0, -1);
}

/* The other cells of the carrier just confirmed, entry `index`, whose
   broadcast read as well. They need no pass of their own. */
static void scan_list_beside(struct app *app, int index) {
    struct lte_band_scan *scan = &app->lte.scan;
    int i;

    for (i = 0; i < scan->looks.count; i++) {
        struct lte_found_cell beside;
        int before = scan->found_count;

        if (scan->looks.identity[i].read < LTE_SCAN_BESIDE_READS ||
            !found_cell(scan->found[index].earfcn,
                        &scan->looks.identity[i].cell, 1, &beside))
            continue;
        scan->found_count = lte_scan_add_beside(scan->found, before, index,
                                                &beside);
        if (scan->found_count == before)
            continue;
        scan->confirm_index++;
        scan->confirm_total++;
        if (scan->selected > index)
            scan->selected++;
    }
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
static void scan_confirm_step(struct app *app, double now, int have_block) {
    struct lte_band_scan *scan = &app->lte.scan;
    struct lte_found_cell *entry = &scan->found[scan->confirm_index];
    int beside = scan->purpose == LTE_SCAN_FOR_OPERATORS;
    int looks = beside ? LTE_SCAN_BESIDE_LOOKS : LTE_SCAN_CONFIRM_LOOKS;
    int looked = have_block && app->frame.pair_count >=
                                   LTE_HALF_FRAME_SAMPLES + LTE_FFT_SIZE;
    enum lte_scan_verdict verdict;
    int other = 0;

    if (!lte_scan_settled(&scan->settled, &scan->step_started, now))
        return;
    if (looked)
        scan_look(app, beside);
    else if (now - scan->step_started < looks * LTE_SCAN_PROBE_SECONDS + 1.0)
        return;   /* still waiting for a block worth looking at */

    /* Asked at every look: an entry kept because it repeats still gives way
       when another cell reads. */
    verdict = lte_scan_confirm(&scan->looks, entry, &other);
    if (verdict == LTE_SCAN_REPLACE)
        found_cell(entry->earfcn, &scan->looks.identity[other].cell, 1, entry);
    if (looked && (verdict == LTE_SCAN_ASK_AGAIN ||
                   (beside && verdict != LTE_SCAN_DROP &&
                    scan->looks.taken < looks)))
        return;
    if (verdict == LTE_SCAN_ASK_AGAIN)
        verdict = LTE_SCAN_DROP;

    if (verdict != LTE_SCAN_DROP) {
        scan->confirm_index++;
        if (beside)
            scan_list_beside(app, scan->confirm_index - 1);
    } else {
        scan->found_count = lte_scan_remove(scan->found, scan->found_count,
                                            scan->confirm_index);
        scan->confirm_dropped++;
        if (scan->selected == scan->confirm_index)
            scan->selected = -1;
        else if (scan->selected > scan->confirm_index)
            scan->selected--;
        /* Whatever followed has moved into this slot, so the index stays
           where it is. */
    }

    if (scan->confirm_index >= scan->found_count) {
        scan->confirming = 0;
        /* `dropped` is the part worth logging: the sweep's gate is
           deliberately loose, so what the confirmation pass took away is the
           measure of how much of the list was never real. */
        debug_log_write("lte-scan", "done, %d cells, %d dropped",
                        scan->found_count, scan->confirm_dropped);
        /* What was read or replaced here may belong higher now, and a scan
           stopped in the last pass keeps the order it has. */
        lte_scan_sort(scan->found, scan->found_count);
        if (!beside || lte_whose_begin(app, now) < 0)
            scan_finish(app);
        return;
    }
    if (scan_tune(app, scan->found[scan->confirm_index].earfcn, now) < 0) {
        scan->confirming = 0;
        scan->running = 0;
    }
}

void update_lte_scan(struct app *app, double now, int have_block) {
    struct lte_band_scan *scan = &app->lte.scan;
    const struct lte_band *band = selected_band(app);

    if (!scan->running || !band)
        return;

    if (scan->asking_whose) {
        if (lte_whose_step(app, now, have_block))
            scan_finish(app);
        return;
    }
    /* Held still, and perhaps moved: this channel begins again. */
    if (now - scan->last_ran >= LTE_SCAN_PAUSE_SECONDS) {
        if (scan_tune(app, scan->confirming
                               ? scan->found[scan->confirm_index].earfcn
                               : lte_scan_candidate(band, scan->candidate),
                      now) < 0)
            scan->running = scan->confirming = 0;
        return;
    }
    scan->last_ran = now;
    if (scan->confirming) {
        scan_confirm_step(app, now, have_block);
        return;
    }

    if (!lte_scan_settled(&scan->settled, &scan->step_started, now))
        return;

    if (have_block &&
        app->frame.pair_count >= LTE_HALF_FRAME_SAMPLES + LTE_FFT_SIZE) {
        int best;

        scan_look(app, 0);
        if (lte_scan_looks_want_more(&scan->looks))
            return;
        best = lte_scan_looks_best(&scan->looks);
        if (best >= 0)
            scan_record(app, lte_scan_candidate(band, scan->candidate),
                        &scan->looks.identity[best].cell,
                        scan->looks.identity[best].read > 0);
    } else if (now - scan->step_started <
               LTE_SCAN_MAX_LOOKS * LTE_SCAN_PROBE_SECONDS + 1.0) {
        return;   /* still waiting for a block worth looking at */
    }

    scan->candidate++;
    if (scan->candidate >= scan->total) {
        /* The band is walked. Now ask the few it listed to say it again --
           seconds against the minutes already spent, and the only part of the
           scan that can take an entry away. */
        if (scan->found_count > 0) {
            scan->confirming = 1;
            scan->confirm_index = 0;
            scan->confirm_total = scan->found_count;
            scan->confirm_dropped = 0;
            if (scan_tune(app, scan->found[0].earfcn, now) < 0) {
                scan->confirming = 0;
                scan->running = 0;
            }
            return;
        }
        debug_log_write("lte-scan", "done, no cells");
        scan->running = 0;
        return;
    }
    if (scan_tune(app, lte_scan_candidate(band, scan->candidate), now) < 0)
        scan->running = 0;
}

/* A step of the read of whose cell this is, and its answer in the scan's list
   when the cell came from there. */
static int read_sib1(struct app *app) {
    int settled = lte_sib1_step(app);

    if (settled)
        lte_whose_keep_answer(app);
    return settled;
}

/*
 * Feed the latest block to the decode.
 *
 * Everything the decode does is `lte_session.h`'s -- the cell search, the
 * reference power, the port coherence, the channel shape, the statistics and
 * the rule that a broadcast counts only when a second one agrees. This is the
 * adapter, and `print_lte()` in headless_run.c is the other. Returns 1 when
 * this block settled whether the current cell's SIB1 could be read.
 */
int update_lte(struct app *app, double now) {
    struct lte_session_event event;
    struct lte_place place = { 1, app->acq.raw_first_pair,
                               app->applied.frequency_hz };
    /* Always collect the trace, not only under the window's `analysis_mode`:
       the browser's cell-search charts are a second reader, and in `web` mode
       that toggle is always off -- the same silent hole fm_spectrum had. The
       cost is small (the profile is ~96 samples either side of the peak the
       search already found, plus a copy of the candidate scores), and a
       computation should not answer to which reader happens to be drawing. */
    struct lte_trace *trace = &app->lte.trace;
    const float *i_samples = app->frame.i_samples;
    const float *q_samples = app->frame.q_samples;
    size_t pairs = app->frame.pair_count;
    double rate = (double)app->applied.sample_rate_hz;
    int factor = lte_rate_multiple(rate);
    int i;

    /* A drift re-check has the receiver on a GSM channel for a moment. The
       session would take that for a new carrier and forget the picked cell. */
    if (app->cal.drift_phase != DRIFT_IDLE)
        return 0;
    /* A borrowed rate is for the message alone: the narrow chain as well would
       cost more than a block of 8.5 ms has. */
    if (lte_sib1_session_borrowing(&app->lte.sib1))
        return read_sib1(app);
    if (factor > 1) {
        struct lte_sib1_samples block = lte_sib1_samples_of(app);

        pairs = lte_narrow_add(&app->lte.narrow, &block);
        if (!pairs)
            return read_sib1(app);
        i_samples = app->lte.narrow.i;
        q_samples = app->lte.narrow.q;
        rate = LTE_SAMPLE_RATE_HZ;
        /* Counted at the recording's rate and joined from several blocks. */
        place.known = 0;
    }

    app->lte.earfcn = lte_earfcn_for_hz((double)app->applied.frequency_hz);
    lte_session_feed(&app->lte.session, i_samples, q_samples, pairs, rate,
                     app->device.full_scale, &place, now, &app->lte.remainder,
                     trace, &event);
    if (event.cell_found)
        lte_sib1_session_observe(&app->lte.sib1, app->applied.frequency_hz,
                                 &app->lte.session.cell,
                                 event.message_confirmed ? &app->lte.session.mib
                                                         : NULL);
    /* Its SIB1 may be under one of these. */
    for (i = 0; i < app->lte.session.carrier_count; i++)
        lte_sib1_session_know(&app->lte.sib1, app->applied.frequency_hz,
                              &app->lte.session.carrier[i].cell,
                              &app->lte.session.carrier[i].mib);

    if (event.cell_found) {
        if (app->lte.session.mib_valid &&
            app->lte.session.mib_pci == app->lte.session.cell.pci) {
            debug_log_write("lte", "pci %d sfn %d ports %d offset %+.1f kHz",
                            app->lte.session.cell.pci,
                            app->lte.session.mib.system_frame_number,
                            app->lte.session.mib.antenna_ports,
                            app->lte.session.cell.frequency_offset_hz / 1e3);
        } else {
            debug_log_write("lte", "pci %d offset %+.1f kHz",
                            app->lte.session.cell.pci,
                            app->lte.session.cell.frequency_offset_hz / 1e3);
        }
    }
    return read_sib1(app);
}
