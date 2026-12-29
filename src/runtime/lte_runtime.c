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
    app->lte.scan.running = 0;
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
    app->lte.scan.step_started = now;
    app->lte.scan.settled = 0;
    lte_scan_channel_clear(&app->lte.scan.channel);
    return 0;
}

void scan_stop(struct app *app) {
    app->lte.scan.running = 0;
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

int scan_start(struct app *app, double now) {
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

int lte_scan_begin(struct app *app, int band_number, double now) {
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
            return scan_start(app, now);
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
    if (!lte_earfcn_downlink_hz(earfcn, &entry->frequency_hz))
        return 0;
    entry->earfcn = earfcn;
    entry->pci = cell->pci;
    entry->pss = cell->pss_correlation;
    entry->sss_margin = cell->sss_correlation - cell->sss_runner_up;
    entry->read = read;
    return 1;
}

/*
 * A cell the scan has not seen before goes in the list.
 *
 * Keyed on the identity rather than the channel, because a strong cell is
 * found from more than one tuning: the correlation survives a kilohertz or
 * two of error, and neighbouring raster points are 100 kHz apart, so the
 * shoulders of a strong carrier answer as well as its centre. The first
 * sighting is the one nearest the true centre, since the scan walks the
 * channels in order within each pass.
 */
static void scan_record(struct app *app, unsigned int earfcn,
                        const struct lte_cell *cell, int read) {
    struct lte_band_scan *scan = &app->lte.scan;
    struct lte_found_cell entry;
    int i;

    if (!found_cell(earfcn, cell, read, &entry))
        return;
    for (i = 0; i < scan->found_count; i++)
        if (scan->found[i].pci == cell->pci)
            return;

    /*
     * And one already found too close to this to be a different carrier.
     * Two real ones are never nearer than the narrowest bandwidth the
     * standard allows; anything closer is this carrier seen from beside
     * itself, under an identity the wrong subcarriers invented. Keep
     * whichever is the better account of it.
     */
    for (i = 0; i < scan->found_count; i++) {
        if (!lte_scan_same_carrier((double)entry.frequency_hz,
                                   (double)scan->found[i].frequency_hz))
            continue;
        if (!lte_scan_better(&entry, &scan->found[i]))
            return;
        scan->found_count = lte_scan_remove(scan->found, scan->found_count, i);
        if (scan->selected >= scan->found_count)
            scan->selected = -1;
        break;
    }
    if (scan->found_count >= LTE_SCAN_MAX_FOUND)
        return;
    scan->found[scan->found_count++] = entry;

    /*
     * Strongest first. The list is read top down and the top of it is where a
     * reader will click, so it should be the cell most likely to reward that
     * -- and the weak end of the list is where a confirmed identity is still
     * worth doubting, which an ordering by confidence says without a caption.
     */
    for (i = scan->found_count - 1; i > 0; i--) {
        struct lte_found_cell swap;
        if (!lte_scan_better(&scan->found[i], &scan->found[i - 1]))
            break;
        swap = scan->found[i - 1];
        scan->found[i - 1] = scan->found[i];
        scan->found[i] = swap;
    }
}

/* One look at the channel tuned to: every cell the block holds, and whether
   its broadcast reads. */
static void scan_look(struct app *app) {
    const struct signal_frame *frame = &app->frame;
    struct lte_scan_channel *channel = &app->lte.scan.channel;
    double rate = (double)app->applied.sample_rate_hz;
    struct lte_cell cells[LTE_MAX_CELLS_PER_CARRIER];
    struct lte_mib mib;
    int count, i;

    channel->looks++;
    count = lte_cell_search_all(frame->i_samples, frame->q_samples,
                                frame->pair_count, rate,
                                app->device.full_scale, cells,
                                LTE_MAX_CELLS_PER_CARRIER, NULL);
    for (i = 0; i < count; i++)
        lte_scan_channel_saw(channel, &cells[i],
                             lte_broadcast_read(frame->i_samples,
                                                frame->q_samples,
                                                frame->pair_count, rate,
                                                &cells[i], &mib, NULL, NULL));
}

void scan_select(struct app *app, int row) {
    struct lte_band_scan *scan = &app->lte.scan;
    if (row < 0 || row >= scan->found_count || !app->receiver_mode)
        return;
    scan->selected = row;
    lte_sib1_give_back(app);
    app->lte.session.cell_valid = 0;
    app->lte.session.mib_valid = 0;
    app->lte.announced_pci = -1;
    retune_receiver(app, scan->found[row].frequency_hz, app->applied.ppm);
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
 * once, loses its place. lte_scan_confirm() is the rule.
 */
static void scan_confirm_step(struct app *app, double now, int have_block) {
    struct lte_band_scan *scan = &app->lte.scan;
    struct lte_found_cell *entry = &scan->found[scan->confirm_index];
    enum lte_scan_verdict verdict = LTE_SCAN_DROP;
    int other = 0;

    if (!scan->settled) {
        if (now - scan->step_started >= LTE_SCAN_SETTLE_SECONDS) {
            scan->settled = 1;
            scan->step_started = now;
        }
        return;
    }

    if (have_block &&
        app->frame.pair_count >= LTE_HALF_FRAME_SAMPLES + LTE_FFT_SIZE) {
        scan_look(app);
        /* Stop early once it has answered: the remaining looks would be spent
           on a question already settled, and this pass is worth having
           because it is cheap. */
        verdict = lte_scan_confirm(&scan->channel, entry, &other);
        if (verdict == LTE_SCAN_ASK_AGAIN)
            return;
    } else if (now - scan->step_started <
               LTE_SCAN_CONFIRM_LOOKS * LTE_SCAN_PROBE_SECONDS + 1.0) {
        return;   /* still waiting for a block worth looking at */
    }

    if (verdict == LTE_SCAN_REPLACE)
        found_cell(entry->earfcn, &scan->channel.identity[other].cell, 1,
                   entry);
    if (verdict != LTE_SCAN_DROP) {
        scan->confirm_index++;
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
        scan->running = 0;
        /* `dropped` is the part worth logging: the sweep's gate is
           deliberately loose, so what the confirmation pass took away is the
           measure of how much of the list was never real. */
        debug_log_write("lte-scan", "done, %d cells, %d dropped",
                        scan->found_count, scan->confirm_dropped);
        if (scan->found_count > 0)
            scan_select(app, 0);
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

    if (scan->confirming) {
        scan_confirm_step(app, now, have_block);
        return;
    }

    if (!scan->settled) {
        /* Samples arriving now were taken while the tuner was still moving,
           or before it moved at all: the pipeline holds the previous
           channel's. */
        if (now - scan->step_started >= LTE_SCAN_SETTLE_SECONDS) {
            scan->settled = 1;
            scan->step_started = now;
        }
        return;
    }

    if (have_block &&
        app->frame.pair_count >= LTE_HALF_FRAME_SAMPLES + LTE_FFT_SIZE) {
        int best;

        scan_look(app);
        if (lte_scan_channel_wants_more(&scan->channel))
            return;
        best = lte_scan_channel_best(&scan->channel);
        if (best >= 0)
            scan_record(app, lte_scan_candidate(band, scan->candidate),
                        &scan->channel.identity[best].cell,
                        scan->channel.identity[best].read > 0);
    } else if (now - scan->step_started <
               LTE_SCAN_MAX_LOOKS * LTE_SCAN_PROBE_SECONDS + 1.0) {
        return;   /* still waiting for a block worth looking at */
    }

    scan->candidate++;
    if (scan->candidate >= scan->total) {
        /* The band is walked. Now ask the few it listed to say it again --
           four seconds against the two minutes already spent, and the only
           part of the scan that can take an entry away. */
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

    /* A borrowed rate is for the message alone: the narrow chain as well would
       cost more than a block of 8.5 ms has. */
    if (lte_sib1_session_borrowing(&app->lte.sib1))
        return lte_sib1_step(app);
    if (factor > 1) {
        struct lte_sib1_samples block = lte_sib1_samples_of(app);

        pairs = lte_narrow_add(&app->lte.narrow, &block);
        if (!pairs)
            return lte_sib1_step(app);
        i_samples = app->lte.narrow.i;
        q_samples = app->lte.narrow.q;
        rate = LTE_SAMPLE_RATE_HZ;
        /* Counted at the recording's rate and joined from several blocks. */
        place.known = 0;
    }

    app->lte.earfcn = lte_earfcn_for_hz((double)app->applied.frequency_hz);
    lte_session_feed(&app->lte.session, i_samples, q_samples, pairs, rate,
                     app->device.full_scale, &place, now, trace, &event);
    if (event.cell_found)
        lte_sib1_session_observe(&app->lte.sib1, app->applied.frequency_hz,
                                 &app->lte.session.cell,
                                 event.message_confirmed ? &app->lte.session.mib
                                                         : NULL);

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
    return lte_sib1_step(app);
}
