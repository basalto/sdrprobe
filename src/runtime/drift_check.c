#include <math.h>
#include <stdio.h>

#include "runtime/app.h"
#include "runtime/calibration_gate.h"
#include "runtime/debug_log.h"
#include "runtime/gps_reference.h"
#include "runtime/runtime.h"

/* Give the receiver back, and only then be idle: idle with the claim still
   live would leave the screen underneath unable to return its own. */
static int let_go(struct app *app) {
    if (receiver_return(app, &app->cal.drift_token) < 0)
        return -1;
    app->cal.drift_phase = DRIFT_IDLE;
    app->cal.drift_last_check_at = monotonic_seconds();
    return 0;
}

int drift_check_end(struct app *app) {
    if (app->cal.drift_phase == DRIFT_IDLE)
        return 0;
    if (let_go(app) < 0)
        return -1;
    app->cal.drift_health = app->cal.drift_health_prev;
    debug_log_write("cal", "drift re-check given up");
    return 0;
}

/*
 * Whether something is walking the receiver, and would be cut in two.
 *
 * Its next step would take the receiver off the calibration's channel, and
 * the check would then put back a step the walk has left. A watch never ends,
 * so it is asked between two of its sweeps; `update_survey()` waits meanwhile.
 */
static int receiver_walking(const struct app *app) {
    const struct survey_session *ss = &app->survey.session;

    if (app->bandscan.running || lte_scan_session_running(&app->lte.scan) ||
        lte_sib1_session_borrowing(&app->lte.sib1) ||
        app->fm.scan.running || nr_scan_running(app))
        return 1;
    return (survey_session_sweeping(ss) &&
            !survey_session_between_sweeps(ss)) ||
           survey_session_confirming(ss) || survey_session_measuring(ss);
}

/* Periodically verify the applied PPM against the calibrated GSM carrier. Each
   check briefly retunes to the calibrated channel, measures the FCCH residual,
   then retunes back to the view frequency, so it only runs when enabled, a
   valid FCCH-backed calibration exists, and no overlay owns the tuning. See
   docs/adr/0006-gsm-drift-indicator.md. */
void update_drift_check(struct app *app, int have_block) {
    if (!app->cal.auto_drift || !app->cal.gsm_valid || !app->receiver_mode)
        return;
    if (app->cal.open || app->set.open)
        return;

    double now = monotonic_seconds();

    if (app->cal.drift_phase == DRIFT_IDLE) {
        if (now - app->cal.drift_last_check_at < DRIFT_CHECK_INTERVAL_SECONDS)
            return;
        /* Nobody asked for this retune, so it waits for a recording or a walk
           rather than cutting it short. */
        if (acquisition_recording_status(&app->acq, NULL, NULL, 0) ||
            receiver_walking(app))
            return;
        app->cal.drift_health_prev = app->cal.drift_health;
        /* Borrowed from whichever decode view is on screen, and given back
           before that view can leave. */
        if (receiver_borrow(app, &app->cal.drift_token) < 0) {
            app->cal.drift_last_check_at = now;
            return;
        }
        if (retune_receiver_at_rate(
                app, app->cal.gsm_tune_hz,
                gsm_measuring_rate(app->applied.sample_rate_hz),
                app->cal.gsm_ppm) < 0) {
            receiver_lease_cancel(&app->lease, &app->cal.drift_token);
            app->cal.drift_last_check_at = now; /* retry next interval */
            return;
        }
        app->cal.drift_recent_count = 0;
        app->cal.drift_phase = DRIFT_SETTLE;
        app->cal.drift_phase_started_at = now;
        app->cal.drift_health = CAL_HEALTH_CHECKING;
        return;
    }

    if (app->cal.drift_phase == DRIFT_SETTLE) {
        if (now - app->cal.drift_phase_started_at >= DRIFT_CHECK_SETTLE_SECONDS) {
            app->cal.drift_phase = DRIFT_MEASURE;
            app->cal.drift_phase_started_at = now;
        }
        return;
    }

    /* DRIFT_MEASURE */
    if (have_block && app->frame.spectrum_ready &&
        app->cal.drift_recent_count < DRIFT_RECENT) {
        struct gsm_fcch_result fcch;
        double target = (double)app->cal.gsm_expected_hz -
                        (double)app->applied.frequency_hz + GSM_FCCH_TONE_HZ;
        if (gsm_fcch_detect(app->frame.i_samples, app->frame.q_samples, app->frame.pair_count,
                            app->applied.sample_rate_hz, target,
                            GSM_FCCH_SEARCH_HALF_HZ, &fcch)) {
            double carrier = (double)app->applied.frequency_hz +
                             fcch.tone_frequency_hz - GSM_FCCH_TONE_HZ;
            app->cal.drift_recent_ppm[app->cal.drift_recent_count++] =
                (carrier - (double)app->cal.gsm_expected_hz) /
                (double)app->cal.gsm_expected_hz * 1000000.0;
        }
    }
    if (now - app->cal.drift_phase_started_at < DRIFT_CHECK_MEASURE_SECONDS)
        return;

    if (let_go(app) < 0) {
        /* Asked again after another measuring time, not on every frame. */
        app->cal.drift_phase_started_at = now;
        debug_log_write("cal", "drift re-check could not return the "
                        "receiver: %s", app->receiver_error);
        return;
    }

    if (app->cal.drift_recent_count >= DRIFT_MIN_MEASUREMENTS) {
        double center = 0.0;
        double spread = 0.0;
        robust_center_spread(app->cal.drift_recent_ppm, app->cal.drift_recent_count,
                             &center, &spread);
        app->cal.drift_ppm = center;
        app->cal.drift_checked_at = app->cal.drift_last_check_at;
        if (fabs(center) >= DRIFT_MAX_PPM) {
            app->cal.drift_health = CAL_HEALTH_DRIFT;
            snprintf(app->cal.drift_notice, sizeof(app->cal.drift_notice),
                     "Frequency drift %+.1f PPM on ARFCN %d -- recalibrate",
                     center, app->cal.gsm_arfcn);
            fprintf(stderr, "GSM drift check: %+.2f PPM on ARFCN %d\n",
                    center, app->cal.gsm_arfcn);
        } else {
            app->cal.drift_health = CAL_HEALTH_GOOD;
            app->cal.drift_notice[0] = '\0';
        }
    } else {
        /* Inconclusive (tone not found); keep the prior state, retry later. */
        app->cal.drift_health = app->cal.drift_health_prev;
    }
    /*
     * The verdict, every time, including the inconclusive one.
     *
     * This check runs unattended every five minutes and interrupts whichever
     * screen is up, and until now it reported only by changing the colour of
     * a dot -- so a session that drifted at three in the morning left nothing
     * saying when, by how much, or how many times the tone was simply not
     * found. `measurements` below is what tells a real "no drift" from a
     * check that never measured anything.
     */
    debug_log_write("cal",
                    "drift %+.2f ppm on arfcn %d, measurements %d, health %s",
                    app->cal.drift_ppm, app->cal.gsm_arfcn,
                    app->cal.drift_recent_count,
                    app->cal.drift_health == CAL_HEALTH_DRIFT ? "drift"
                        : app->cal.drift_health == CAL_HEALTH_GOOD ? "good"
                        : "unknown");
}

/*
 * The same question put to a GPS's pulse, whenever the clock was looked at.
 *
 * It needs no retune, so it interrupts nobody and is not the opt-in one: while
 * it answers, the GSM re-check has nothing to add and stays away. It judges the
 * correction in force whoever measured it. Zero with no measurement behind it
 * is no correction, and is not told that it has drifted.
 */
void update_pulse_drift(struct app *app, double now) {
    struct calibration *cal = &app->cal;
    double crystal_ppm = 0.0, spread = 0.0;
    enum gps_reading reading;
    int held, was = cal->drift_health;

    reading = gps_reference_observe(&cal->pulse, &app->clock.last, now,
                                    &crystal_ppm);
    if (!gps_reading_usable(reading))
        cal->pulse_count = 0;
    if (reading != GPS_READING_MEASURED)
        return;
    cal->pulse_crystal_ppm[cal->pulse_count++ % PULSE_DRIFT_RECENT] =
        crystal_ppm;
    if (cal->pulse_count < PULSE_DRIFT_MIN_READINGS ||
        cal->drift_phase != DRIFT_IDLE)
        return;
    if (app->applied.ppm == 0 && !cal->gsm_valid && !cal->lte_valid &&
        !cal->gps_valid)
        return;

    held = cal->pulse_count < PULSE_DRIFT_RECENT ? cal->pulse_count
                                                 : PULSE_DRIFT_RECENT;
    robust_center_spread(cal->pulse_crystal_ppm, held, &crystal_ppm, &spread);
    cal->drift_ppm = gps_reference_residual(app->applied.ppm, crystal_ppm);
    cal->drift_checked_at = cal->drift_last_check_at = now;
    if (fabs(cal->drift_ppm) >= DRIFT_MAX_PPM) {
        cal->drift_health = CAL_HEALTH_DRIFT;
        snprintf(cal->drift_notice, sizeof(cal->drift_notice),
                 "The GPS pulse puts the receiver %+.1f PPM off -- "
                 "recalibrate", cal->drift_ppm);
    } else {
        cal->drift_health = CAL_HEALTH_GOOD;
        cal->drift_notice[0] = '\0';
    }
    /* The verdict every few seconds would bury the log: when it changes. */
    if (cal->drift_health != was)
        debug_log_write("cal",
                        "drift %+.2f ppm on the gps pulse, crystal_ppm %.2f, "
                        "measurements %d, health %s", cal->drift_ppm,
                        crystal_ppm, held,
                        cal->drift_health == CAL_HEALTH_DRIFT ? "drift"
                                                              : "good");
}
