/*
 * GSM's runtime: tuning a channel, feeding the synchronization decoder,
 * entering and leaving the view, and starting a recording.
 *
 */

#include <stdio.h>
#include <string.h>

#include "core/hertz.h"
#include "runtime/app.h"
#include "runtime/debug_log.h"
#include "tech/gsm_continuity.h"
#include "runtime/runtime.h"

void gsm_tune_selected(struct app *app, int arfcn) {
    hertz expected;
    if (arfcn < 1 || arfcn > 124 ||
        !gsm_downlink_hz((unsigned int)arfcn, &expected))
        return;
    app->gsm.selected_arfcn = arfcn;
    app->gsm.selected_hz = (double)expected;
    if (app->receiver_mode)
        retune_receiver(app, expected - 400000U, app->applied.ppm);

    app->gsm.session.sch_valid = 0;
    gsm_continuity_reset(&app->gsm.session.continuity);
    memset(&app->gsm.session.cell, 0, sizeof(app->gsm.session.cell)); /* a different cell */
}

/*
 * Feed the inspected channel's latest block to the decode.
 *
 * The channel carrier sits at +400 kHz, because gsm_tune_selected() tunes that
 * far below it. Everything past this line is `gsm_session.h`'s -- this is the
 * adapter.
 */
void update_gsm_sch(struct app *app, double now,
                    struct gsm_session_event *out) {
    struct gsm_session_event event;

    if (out)
        memset(out, 0, sizeof(*out));

    if (app->gsm.selected_hz <= 0.0 || app->bandscan.walk.running ||
        app->frame.pair_count == 0)
        return;
    gsm_session_feed(&app->gsm.session, app->frame.i_samples, app->frame.q_samples,
                     app->frame.pair_count, (double)app->applied.sample_rate_hz,
                     app->gsm.selected_hz - (double)app->applied.frequency_hz,
                     now, &event);

    if (event.sch_decoded) {
        debug_log_write("gsm-sch", "bsic %d (ncc %d bcc %d) fn %u",
                        app->gsm.session.sch.bsic,
                        app->gsm.session.sch.ncc,
                        app->gsm.session.sch.bcc,
                        app->gsm.session.sch.frame_number);
    }
    if (event.broadcast_read) {
        debug_log_write("gsm-bcch", "mcc %d mnc %d lac %d ci %d",
                        event.si.mcc, event.si.mnc, event.si.lac, event.si.cell_id);
    }
    if (out)
        *out = event;
}

int start_record(struct app *app) {
    char basename[64];
    int arfcn = app->gsm.selected_arfcn > 0 ? app->gsm.selected_arfcn : 0;

    snprintf(basename, sizeof(basename), "gsm_arfcn%d", arfcn);
    return start_capture_record(app, basename, "gsm", arfcn,
                                arfcn > 0 ? 400000.0 : 0.0,
                                ACQUISITION_RECORD_BUTTON_SECONDS);
}

void view_gsm_defaults(struct app *app) {
    app->gsm.session.options = GSM_OPT_FILTER | GSM_OPT_FINECFO |
                               GSM_OPT_TRELLIS;
    /*
     * No channel has been measured yet, and the sentinel is how the chart is
     * told so. Zero is not the sentinel: left at it, the scan chart drew all
     * 124 channels pinned at 0 dBFS -- a full band of signal, out of an array
     * nothing had written to. Tuning straight to a channel with --arfcn skips
     * the scan, so this is the state the view opens in.
     */
    gsm_scan_session_clear(&app->bandscan.walk);
}

void gsm_back_to_scan(struct app *app) {
    app->gsm.selected_arfcn = 0;
    app->gsm.selected_hz = 0.0;
    /* Or the charts of its last burst would go on being sent. */
    app->gsm.session.sch_valid = 0;
}

int gsm_resume_inspecting(struct app *app) {
    if (app->gsm.selected_hz <= 0.0)
        return 0;
    app->gsm.selected_arfcn = gsm_arfcn_for_hz(app->gsm.selected_hz);
    return 1;
}

int gsm_scan_begin(struct app *app) {
    if (start_scan(app) < 0)
        return -1;
    app->bandscan.autoselect = 1;
    return 0;
}

void gsm_scan_stop(struct app *app) {
    app->bandscan.walk.running = 0;
    app->bandscan.autoselect = 0;
    scan_release_receiver(app);
}

void enter_gsm(struct app *app, double now) {
    (void)now;
    /* Borrow where the operator had it, before anything below moves it. */
    receiver_borrow(app, &app->gsm.lease_token, NULL);
    int arfcn = 0;
    if (app->cal.gsm_arfcn > 0)
        arfcn = app->cal.gsm_arfcn;
    else if (app->gsm.selected_arfcn > 0)
        arfcn = app->gsm.selected_arfcn;
    if (arfcn > 0) {
        gsm_tune_selected(app, arfcn);
    } else if (app->receiver_mode) {
        gsm_scan_begin(app);
    }
}

/* Leave the GSM decode view: stop any scan and restore the entry tuning. */
void leave_gsm(struct app *app) {
    /* Inside out: a scan borrowed the receiver from this view, and the lease
       refuses to let this view return while somebody else still holds it. */
    gsm_scan_stop(app);
    receiver_return(app, &app->gsm.lease_token);
    app->gsm.selected_hz = 0.0;
    app->gsm.session.sch_valid = 0;
}
