/*
 * LTE's runtime: entering and leaving the view at 1.92 MS/s, moving the
 * receiver where a band scan wants it (lte_scan_session.h), and one block of
 * cell search and broadcast decode.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "core/hertz.h"
#include "model/lte_view_model.h"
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
    app->lte.band_index = 1;
    lte_scan_session_clear(&app->lte.scan);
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
    int index = app->lte.band_index;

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
    hertz low = 0, high = 0, first = 0;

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

static int lte_scanning(const struct app *app) {
    return lte_scan_session_running(&app->lte.scan);
}

void enter_lte(struct app *app, double now) {
    (void)now;
    if (!app->receiver_mode)
        return;
    if (receiver_borrow(app, &app->lte.lease_token, lte_scanning) < 0)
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

/* Or a scan would stop looking under the cells it reads, and say nothing. */
_Static_assert(LTE_REMAINDER_PAIRS == SAMPLE_BLOCK_PAIRS,
               "a block has to fit where a cell is taken out of it");

static void show_row(struct app *app, int row, int pci);

/* What a scan that ended by itself found, and somewhere to look: the strongest
   cell, with nobody having picked one. */
static void scan_finished(struct app *app) {
    const struct lte_scan_session *scan = &app->lte.scan;
    int i, known = 0;

    for (i = 0; i < scan->found_count; i++)
        known += scan->found[i].whose == LTE_WHOSE_READ;
    if (!scan->found_count && !scan->confirm_dropped)
        debug_log_write("lte-scan", "done, no cells");
    else if (scan->purpose == LTE_SCAN_FOR_OPERATORS && scan->found_count)
        debug_log_write("lte-scan", "%d of %d cells said whose they are",
                        known, scan->found_count);
    show_row(app, 0, -1);
}

/* Do what the scan asked for. */
static void scan_obey(struct app *app, struct lte_scan_event *event,
                      int have_block) {
    struct lte_scan_session *scan = &app->lte.scan;

    if (event->confirmed)
        debug_log_write("lte-scan", "done, %d cells, %d dropped",
                        scan->found_count, scan->confirm_dropped);
    while (event->retune_hz) {
        double arrived;

        if (receiver_walk(app, &app->lte.lease_token, event->retune_hz, 0,
                          &arrived) == 0) {
            lte_scan_session_tuned(scan, &app->lte.sib1, arrived);
            break;
        }
        lte_scan_session_refused(scan, app->receiver_error, event);
        if (scan->problem[0])
            debug_log_write("lte-scan", "ended early: %s", scan->problem);
    }
    if (event->give_back)
        lte_sib1_give_back(app);
    if (event->read_sib1) {
        if (have_block)
            lte_sib1_step(app);
        else
            lte_sib1_unstick(app);
    }
    if (event->finished)
        scan_finished(app);
}

void scan_stop(struct app *app) {
    if (app->lte.scan.phase == LTE_SCAN_WHOSE) {
        /* The last block may have answered, and the scan not yet looked. */
        lte_scan_session_keep_answer(&app->lte.scan, &app->lte.sib1);
        lte_sib1_give_back(app);
    }
    lte_scan_session_stop(&app->lte.scan);
}

/* The cell on screen, and what its charts are drawn from: nothing searches a
   block for the view while a scan runs, so they would not be replaced. */
static void drop_cell(struct app *app) {
    app->lte.session.cell_valid = 0;
    app->lte.session.mib_valid = 0;
    app->lte.session.measured.ports_valid = 0;
    memset(&app->lte.trace, 0, sizeof(app->lte.trace));
}

/*
 * Choosing a band abandons what the last one found: the list is this band's,
 * and leaving a neighbour's cells in it would invite tuning to a frequency
 * this scan never checked.
 */
void lte_choose_band(struct app *app, int index) {
    scan_stop(app);
    lte_sib1_give_back(app);
    app->lte.band_index = index;
    lte_scan_session_clear(&app->lte.scan);
    drop_cell(app);
    park_in_band(app);
}

int scan_start(struct app *app, enum lte_scan_purpose purpose, double now) {
    const struct lte_band *band = selected_band(app);
    struct lte_scan_event event;

    if (!app->receiver_mode || !band)
        return -1;
    lte_sib1_give_back(app);
    /* Nothing would be found at any other rate. */
    if (!lte_on_grid(app)) {
        snprintf(app->lte.scan.problem, sizeof(app->lte.scan.problem),
                 "An LTE scan needs 1.92 MS/s, and the receiver is at %.3f.",
                 app->applied.sample_rate_hz / 1e6);
        return -1;
    }
    drop_cell(app);
    debug_log_write("lte-scan", "begin band %d, %d channels, ~%.0f s",
                    band->band, lte_scan_count(band), lte_scan_seconds(band));
    lte_scan_session_begin(&app->lte.scan, band, purpose, now, &event);
    scan_obey(app, &event, 0);
    return lte_scan_session_running(&app->lte.scan) ? 0 : -1;
}

int lte_scan_begin(struct app *app, int band_number,
                   enum lte_scan_purpose purpose, double now) {
    int bands[LTE_BANDS_MAX];
    int count = view_lte_bands(app, bands);
    int i;

    app->lte.scan.problem[0] = '\0';
    for (i = 0; i < count; i++)
        if (bands[i] == band_number) {
            app->lte.band_index = i;
            return scan_start(app, purpose, now);
        }
    return -1;
}

void update_lte_scan(struct app *app, double now, int have_block) {
    struct lte_scan_block block;
    struct lte_scan_event event;

    if (!lte_scan_session_running(&app->lte.scan))
        return;
    block.i_samples = app->frame.i_samples;
    block.q_samples = app->frame.q_samples;
    block.pair_count = app->frame.pair_count;
    block.sample_rate = (double)app->applied.sample_rate_hz;
    block.full_scale = app->device.full_scale;
    block.centre_hz = app->applied.frequency_hz;
    block.room = &app->lte.remainder;
    lte_scan_session_tick(&app->lte.scan, have_block ? &block : NULL,
                          &app->lte.sib1, now, &event);
    scan_obey(app, &event, have_block);
}

/* Tune to a row of the scan's list, keeping to `pci` there, or to whichever is
   found when it is negative. */
static void show_row(struct app *app, int row, int pci) {
    struct lte_scan_session *scan = &app->lte.scan;
    if (row < 0 || row >= scan->found_count || !app->receiver_mode)
        return;
    scan->selected = row;
    lte_sib1_give_back(app);
    lte_session_pick(&app->lte.session, scan->found[row].frequency_hz, pci);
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
    struct lte_scan_session *scan = &app->lte.scan;
    int i;

    lte_sib1_give_back(app);
    lte_session_pick(&app->lte.session, app->applied.frequency_hz, pci);
    scan->selected = -1;
    for (i = 0; i < scan->found_count; i++)
        if (scan->found[i].pci == pci &&
            scan->found[i].earfcn ==
                (unsigned int)lte_earfcn_for_hz(
                    (double)app->applied.frequency_hz))
            scan->selected = i;
}

/* A step of the read of whose cell this is, and its answer in the scan's list
   when the cell came from there. */
static int read_sib1(struct app *app) {
    int settled = lte_sib1_step(app);

    if (settled)
        lte_scan_session_keep_answer(&app->lte.scan, &app->lte.sib1);
    return settled;
}

/*
 * Feed the latest block to the decode.
 *
 * Everything the decode does is `lte_session.h`'s -- the cell search, the
 * reference power, the port coherence, the channel shape, the statistics and
 * the rule that a broadcast counts only when a second one agrees. This is the
 * adapter, and `print_lte()` in headless_run.c is the other. Returns what this
 * block settled of the current cell, as LTE_SETTLED_ bits.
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

/* The tuning is the applied one: the crystal's error in ppm is an offset over
   this carrier and means nothing without it. */
void lte_view_context_from(const struct app *app, double now,
                           struct lte_view_context *out) {
    const struct lte_band *band = selected_band(app);
    const struct lte_band *tuned = lte_band_for_earfcn(app->lte.earfcn);

    memset(out, 0, sizeof(*out));
    out->centre_hz = app->applied.frequency_hz;
    out->tuned_band = tuned ? tuned->band : 0;
    out->tuned_band_name = tuned ? tuned->name : NULL;
    if (band) {
        out->band_number = band->band;
        out->scan_channels = lte_scan_count(band);
        out->scan_first_pass_seconds = lte_scan_first_pass_seconds(band);
        out->scan_all_seconds = lte_scan_seconds(band);
        if (app->lte.scan.phase == LTE_SCAN_SWEEP)
            lte_earfcn_downlink_hz(
                lte_scan_candidate(band, app->lte.scan.candidate),
                &out->scan_candidate_hz);
    }
    out->on_grid = lte_on_grid(app);
    out->receiver_mode = app->receiver_mode;
    out->now = now;
    out->band_count = view_lte_bands(app, out->bands);
    out->nr_band_count = nr_view_bands(app, out->nr_bands);
}
