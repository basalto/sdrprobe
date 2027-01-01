/*
 * The GSM band scan, for the GSM view and the Calibration tab: moving the
 * receiver for `gsm_scan_session.h`, and what each does with the answer.
 */

#include <stdio.h>
#include <string.h>

#include "runtime/app.h"
#include "runtime/debug_log.h"
#include "runtime/runtime.h"

static int gsm_scanning(const struct app *app) {
    return app->bandscan.walk.running;
}

/* Move the receiver where the walk wants it. A refusal is answered with the
   next step, so this goes on until one is taken or there is none to try. */
static void scan_obey(struct app *app, struct gsm_scan_event *ev) {
    struct gsm_scan_session *walk = &app->bandscan.walk;

    while (ev->retune_hz) {
        uint32_t rate = gsm_measuring_rate(app->applied.sample_rate_hz);
        uint32_t hz = ev->retune_hz;

        if ((rate == app->applied.sample_rate_hz
                 ? retune_receiver(app, hz, app->applied.ppm)
                 : retune_receiver_at_rate(app, hz, rate,
                                           app->applied.ppm)) == 0) {
            gsm_scan_session_tuned(walk, monotonic_seconds());
            return;
        }
        gsm_scan_session_refused(walk, app->receiver_error, ev);
    }
}

static void scan_over(struct app *app) {
    const struct gsm_scan_session *walk = &app->bandscan.walk;
    int chosen = scan_choose(walk->power, walk->bcch_conf);

    /*
     * `bcch` separately from `chosen` because they can differ and the
     * difference is the whole answer: scan_choose() falls back to the
     * loudest channel when nothing carried a broadcast carrier, so a
     * `chosen` with `bcch 0` beside it is "something to look at" rather
     * than "a GSM channel".
     */
    debug_log_write("gsm-scan", "done, %d steps, %d refused, chose arfcn %d, "
                    "bcch %d, confidence %.2f",
                    walk->plan.step_count, walk->refused, chosen,
                    scan_select_bcch(walk->power, walk->bcch_conf),
                    chosen > 0 ? (double)walk->bcch_conf[chosen] : 0.0);
    if (chosen > 0 && app->bandscan.autoselect &&
        app->tab == TAB_DECODE && app->decode == DECODE_GSM &&
        !app->cal.open) {
        app->bandscan.autoselect = 0;
        gsm_tune_selected(app, chosen); /* show the best channel above */
        /* Keeping this channel is the point of having scanned, so the
           claim is given up rather than returned -- the same shape as the
           survey's "Open waterfall" handoff. */
        receiver_commit(app, &app->bandscan.lease_token);
        return;
    }
    /* Nobody asked to go anywhere, so put the receiver back on the channel the
       GSM view was inspecting. */
    if (!gsm_resume_inspecting(app))
        app->gsm.selected_arfcn = chosen;
    receiver_return(app, &app->bandscan.lease_token);
    if (!app->cal.open)
        return;
    if (walk->refused)
        snprintf(app->cal.status, sizeof(app->cal.status),
                 "GSM 900 scanned but for %d of %d steps: %.95s",
                 walk->refused, walk->plan.step_count, walk->why);
    else
        snprintf(app->cal.status, sizeof(app->cal.status),
                 "GSM 900 scanned; pick a channel with a tone");
}

void update_scan(struct app *app) {
    struct gsm_scan_block block;
    struct gsm_scan_event ev;

    if (!gsm_scanning(app) || !app->frame.spectrum_ready)
        return;
    block.i_samples = app->frame.i_samples;
    block.q_samples = app->frame.q_samples;
    block.pair_count = app->frame.pair_count;
    block.spectrum = app->frame.spectrum_average;
    block.centre_hz = (double)app->applied.frequency_hz;
    block.sample_rate = (double)app->applied.sample_rate_hz;
    gsm_scan_session_tick(&app->bandscan.walk, &block, monotonic_seconds(),
                          &ev);
    scan_obey(app, &ev);
    if (ev.finished)
        scan_over(app);
}

int start_scan(struct app *app) {
    struct gsm_scan_session *walk = &app->bandscan.walk;
    struct gsm_scan_event ev;
    int held = receiver_lease_token_active(&app->bandscan.lease_token);

    if (!app->receiver_mode) {
        snprintf(app->receiver_error, sizeof(app->receiver_error),
                 "Channel scan requires a live receiver");
        return -1;
    }
    if (gsm_scan_session_begin(
            walk, (double)gsm_measuring_rate(app->applied.sample_rate_hz),
            &ev) < 0) {
        snprintf(app->receiver_error, sizeof(app->receiver_error),
                 "Channel scan requires a sample rate of at least 1 MS/s");
        return -1;
    }
    /*
     * Borrowed from whatever the GSM view had tuned, so finishing puts the
     * receiver back on the channel being inspected rather than on whatever
     * was on screen before GSM was entered. A rescan while the claim is still
     * held keeps it: where the scan should return to has not changed.
     */
    if (!held && receiver_borrow(app, &app->bandscan.lease_token,
                                 gsm_scanning) < 0) {
        walk->running = 0;
        return -1;
    }
    app->gsm.selected_arfcn = 0;
    scan_obey(app, &ev);
    if (!gsm_scanning(app)) {
        /* Refused at every step, and the reason is the caller's to quote. A
           claim made here never moved the receiver; one held from a walk this
           cut short did. */
        if (held)
            receiver_return(app, &app->bandscan.lease_token);
        else
            receiver_lease_cancel(&app->lease, &app->bandscan.lease_token);
        snprintf(app->receiver_error, sizeof(app->receiver_error), "%s",
                 walk->why);
        return -1;
    }
    debug_log_write("gsm-scan", "begin, %d steps, %.1f s",
                    walk->plan.step_count,
                    walk->plan.step_count *
                        (SCAN_STEP_SETTLE_SECONDS + SCAN_STEP_PROBE_SECONDS));
    return 0;
}

/*
 * Stop owning the receiver, for the paths that abandon a scan from outside it
 * -- leaving the GSM view while one runs, or opening calibration. The lease
 * refuses an out-of-order return, so the inner claim has to go first or the
 * outer owner cannot give the receiver back at all.
 *
 * A no-op when no scan is running, so callers need no guard.
 */
void scan_release_receiver(struct app *app) {
    receiver_return(app, &app->bandscan.lease_token);
}
