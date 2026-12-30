/*
 * The search for a calibration reference, one block of it.
 *
 * `startup_session.{c,h}` is the machine itself and already knows nothing about
 * a screen; this is the adapter around it that `frame_advance()` calls --
 * taking and giving back the receiver, obeying a retune it asked for. The
 * browser's Auto button and `--calibrate auto` both drive it.
 */

#include <stdio.h>
#include <string.h>

#include "runtime/app.h"
#include "runtime/debug_log.h"
#include "runtime/runtime.h"

/* Give the receiver back, whatever happened to the measurement. */
void startup_release(struct app *app) {
    struct startup_view *s = &app->startup;

    if (receiver_lease_token_active(&s->lease_token))
        receiver_return(app, &s->lease_token);
    s->retune_pending = 0;
}

/* Whether this receiver can be asked about GSM 900 at all. A tuner with a
   reach hole over the band would otherwise be sent to scan where it cannot
   hear and report an absence it never tested. */
static int gsm_reachable(const struct app *app) {
    double lower = app->device.tune_lower_hz;
    double upper = app->device.tune_upper_hz;

    if (lower <= 0.0 || upper <= 0.0)
        return 0;
    return lower <= SCAN_BAND_LOWER_HZ && upper >= SCAN_BAND_UPPER_HZ;
}

static const struct lte_band *fallback_band(const struct app *app) {
    int bands[LTE_BANDS_MAX];
    int count = view_lte_bands(app, bands);
    int at = app->startup.band;

    if (count <= 0)
        return NULL;
    if (at < 0 || at >= count)
        at = 0;
    return lte_band_for_number(bands[at]);
}

int startup_begin(struct app *app, int cross_check) {
    struct startup_view *s = &app->startup;
    struct startup_session_event ev;

    if (receiver_borrow(app, &s->lease_token) < 0) {
        snprintf(s->session.status, sizeof(s->session.status),
                 "Could not take the receiver: %.100s", app->receiver_error);
        return -1;
    }
    if (startup_session_begin(&s->session,
                              (double)gsm_measuring_rate(
                                  app->applied.sample_rate_hz),
                              app->applied.ppm, gsm_reachable(app),
                              fallback_band(app), monotonic_seconds(),
                              &ev) < 0) {
        /* Nothing to measure at all: the machine says so in words, and the
           receiver is released at once rather than waiting for a budget. */
        receiver_lease_cancel(&app->lease, &s->lease_token);
        debug_log_write("startup", "no reference available: %.140s",
                        s->session.status);
        return -1;
    }
    s->session.cross_check = cross_check;
    debug_log_write("startup", "begin, %s",
                    startup_phase_name(s->session.phase));
    s->pending_hz = ev.retune_hz;
    s->pending_rate_hz = ev.retune_rate_hz;
    s->retune_pending = ev.retune_hz != 0;
    return 0;
}

/*
 * One frame of the machine, and the adapter work around it.
 *
 * Called every frame with `have_block` as a **parameter rather than a guard**:
 * a scan step is over on its own clock, so skipping the tick on a frame with
 * no block costs a block a step -- which is the fault a 13-step sweep that
 * folded 39 blocks instead of 26 was made of.
 */
void update_startup(struct app *app, int have_block) {
    struct startup_view *s = &app->startup;
    struct startup_block block;
    struct startup_session_event ev;
    double now = monotonic_seconds();

    if (!app->cal.searching)
        return;

    /*
     * The tuning the machine asked for, obeyed here -- it never touches the
     * receiver itself. The settle starts when the tuner has actually moved,
     * which is what `startup_session_retuned()` is told and why a retune that
     * takes a tenth of a second does not silently cost a step its settle.
     */
    if (s->retune_pending) {
        int ok;

        s->retune_pending = 0;
        if (s->pending_rate_hz)
            ok = retune_receiver_at_rate(app, s->pending_hz,
                                         s->pending_rate_hz,
                                         app->applied.ppm) == 0;
        else
            ok = retune_receiver_at_rate(
                     app, s->pending_hz,
                     gsm_measuring_rate(app->applied.sample_rate_hz),
                     app->applied.ppm) == 0;
        if (ok)
            startup_session_retuned(&s->session, monotonic_seconds());
        else
            startup_session_retune_failed(&s->session, s->pending_hz,
                                          app->receiver_error, &ev);
    }

    memset(&block, 0, sizeof(block));
    if (have_block) {
        block.i_samples = app->frame.i_samples;
        block.q_samples = app->frame.q_samples;
        block.pair_count = app->frame.pair_count;
        block.spectrum = app->frame.spectrum_average;
        block.centre_hz = (double)app->applied.frequency_hz;
        block.sample_rate = (double)app->applied.sample_rate_hz;
    }
    startup_session_tick(&s->session, &block,
                         have_block && app->frame.spectrum_ready, now, &ev);

    if (ev.candidate_rejected)
        debug_log_write("startup", "rejected arfcn %d: %.140s",
                        s->session.rejected_arfcn, s->session.rejected_why);
    if (ev.scan_finished)
        debug_log_write("startup", "scan done, %s, arfcn %d, earfcn %u",
                        startup_phase_name(s->session.phase), s->session.arfcn,
                        s->session.earfcn);
    if (ev.measured)
        debug_log_write("startup",
                        "measure %d observed_ppm %.2f centre_ppm %.2f "
                        "sem_ppm %.2f spread_ppm %.2f source %s quality %.2f",
                        s->session.track.measurements,
                        s->session.expected_hz
                            ? s->session.offset_hz /
                                  (double)s->session.expected_hz * 1e6
                            : 0.0,
                        s->session.track.recent_center,
                        s->session.track.recent_sem,
                        s->session.track.recent_spread,
                        startup_session_source(&s->session) ==
                                CALIBRATION_SOURCE_FCCH ? "fcch" : "lte",
                        (double)s->session.quality);
    if (ev.finished)
        debug_log_write("startup",
                        "result %s reason %s measurements %d sem_ppm %.2f "
                        "suggested_ppm %g",
                        startup_phase_name(s->session.phase),
                        startup_reason_name(s->session.reason),
                        s->session.track.measurements,
                        s->session.track.recent_sem,
                        s->session.suggested_ppm);

    if (ev.retune_hz) {
        s->pending_hz = ev.retune_hz;
        s->pending_rate_hz = ev.retune_rate_hz;
        s->retune_pending = 1;
    }
    if (ev.release_receiver)
        startup_release(app);
    if (app->cal.searching)
        calibration_follow_search(app, &s->session);
}
