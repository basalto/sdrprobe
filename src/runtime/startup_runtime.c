/*
 * The machine that finds and measures a calibration reference, one block of it.
 *
 * `startup_session.{c,h}` is the machine and knows nothing about a screen; this
 * is the adapter around it that `frame_advance()` calls, obeying a retune it
 * asked for. The browser's Auto and Start are driven here. `--calibrate` has
 * its own loop and shares `startup_obey()`.
 */

#include <stdio.h>
#include <string.h>

#include "core/hertz.h"
#include "runtime/app.h"
#include "runtime/debug_log.h"
#include "runtime/runtime.h"

/* Give the receiver back, whatever happened to the measurement. */
void startup_release(struct app *app) {
    struct startup_view *s = &app->startup;

    if (receiver_lease_token_active(&s->lease_token))
        receiver_return(app, &s->lease_token);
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

/*
 * Move the receiver where the machine wants it, and tell it what came of that.
 *
 * A refusal is answered with another tuning or with the end of the search, so
 * this goes on until one is taken or there is none to try, and `ev` has all
 * that happened on the way.
 */
void startup_obey(struct app *app, struct startup_session *s,
                  struct startup_session_event *ev) {
    while (ev->retune_hz) {
        struct startup_session_event next;
        double arrived;
        hertz hz = ev->retune_hz;
        uint32_t rate = ev->retune_rate_hz
                            ? ev->retune_rate_hz
                            : gsm_measuring_rate(app->applied.sample_rate_hz);

        ev->retune_hz = 0;
        if (receiver_walk(app, &app->startup.lease_token, hz, rate,
                          &arrived) == 0) {
            startup_session_retuned(s, arrived);
            return;
        }
        startup_session_retune_failed(s, hz, app->receiver_error, &next);
        ev->retune_hz = next.retune_hz;
        ev->retune_rate_hz = next.retune_rate_hz;
        ev->scan_finished |= next.scan_finished;
        ev->candidate_rejected |= next.candidate_rejected;
        ev->measure_began |= next.measure_began;
        ev->finished |= next.finished;
        ev->release_receiver |= next.release_receiver;
    }
}

static int startup_searching(const struct app *app) {
    return startup_session_running(&app->startup.session);
}

int startup_begin(struct app *app, int cross_check) {
    struct startup_view *s = &app->startup;
    struct startup_session_event ev;

    if (receiver_borrow(app, &s->lease_token, startup_searching) < 0) {
        snprintf(s->session.status, sizeof(s->session.status),
                 "Could not take the receiver: %.100s", app->receiver_error);
        return -1;
    }
    if (startup_session_begin(&s->session,
                              (double)gsm_measuring_rate(
                                  app->applied.sample_rate_hz),
                              app->applied.ppm, gsm_reachable(app),
                              selected_band(app), monotonic_seconds(),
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
    startup_obey(app, &s->session, &ev);
    if (startup_session_running(&s->session))
        return 0;
    startup_release(app);
    debug_log_write("startup", "ended at once: %.140s", s->session.status);
    return -1;
}

/* The page's own measurement, of a channel somebody named. A GPS's pulse is
   timed without the machine (gps_calibration.c). */
static int measuring_named(const struct app *app) {
    return app->cal.running && app->cal.technology != CALIBRATE_ON_GPS;
}

static void log_search(const struct startup_session *s,
                       const struct startup_session_event *ev);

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
    int searching = app->cal.searching;

    if (!searching && !measuring_named(app))
        return;

    memset(&block, 0, sizeof(block));
    if (have_block) {
        block.i_samples = app->frame.i_samples;
        block.q_samples = app->frame.q_samples;
        block.pair_count = app->frame.pair_count;
        block.spectrum = app->frame.spectrum_average;
        block.scratch = app->cal.workspace;
        block.centre_hz = (double)app->applied.frequency_hz;
        block.sample_rate = (double)app->applied.sample_rate_hz;
    }
    startup_session_tick(&s->session, &block,
                         have_block && app->frame.spectrum_ready, now, &ev);
    startup_obey(app, &s->session, &ev);

    if (searching)
        log_search(&s->session, &ev);
    if (ev.release_receiver)
        startup_release(app);
    calibration_follow(app, &s->session);
    if (!searching && ev.measured)
        calibration_log_measure(app);
}

static void log_search(const struct startup_session *s,
                       const struct startup_session_event *ev) {
    if (ev->candidate_rejected)
        debug_log_write("startup", "rejected arfcn %d: %.140s",
                        s->rejected_arfcn, s->rejected_why);
    if (ev->scan_finished)
        debug_log_write("startup", "scan done, %s, arfcn %d, earfcn %u",
                        startup_phase_name(s->phase), s->arfcn,
                        s->earfcn);
    if (ev->measured)
        debug_log_write("startup",
                        "measure %d observed_ppm %.2f centre_ppm %.2f "
                        "sem_ppm %.2f spread_ppm %.2f source %s quality %.2f",
                        s->track.measurements,
                        s->expected_hz
                            ? s->offset_hz /
                                  (double)s->expected_hz * 1e6
                            : 0.0,
                        s->track.recent_center,
                        s->track.recent_sem,
                        s->track.recent_spread,
                        startup_session_source(s) ==
                                CALIBRATION_SOURCE_FCCH ? "fcch" : "lte",
                        (double)s->quality);
    if (ev->finished)
        debug_log_write("startup",
                        "result %s reason %s measurements %d sem_ppm %.2f "
                        "suggested_ppm %g",
                        startup_phase_name(s->phase),
                        startup_reason_name(s->reason),
                        s->track.measurements,
                        s->track.recent_sem,
                        s->suggested_ppm);
}
