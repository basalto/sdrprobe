#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <string.h>

#include "runtime/app.h"
#include "runtime/calibration_gate.h"
#include "runtime/debug_log.h"
#include "runtime/installation.h"
#include "runtime/runtime.h"

/*
 * What follows a receiver taking a correction, measured or not.
 *
 * This was once inline in one button's handler, so the browser's Apply --
 * which reaches the receiver through `settings_apply()` -- did none of it: the
 * correction was lost at the next start, the health indicator stayed grey and
 * the drift re-check never ran (`web-visualization/18`). A typed correction,
 * and one restored for a site, end in `calibration_correction_moved()`.
 *
 * Apart from `calibration_runtime.c` so its check needs no cell search and no
 * scan.
 */

int calibration_lock_take(const struct app *app,
                          struct calibration_lock *out) {
    memset(out, 0, sizeof(*out));
    if (!app->cal.open || !app->cal.track.stable)
        return -1;
    out->ppm = app->cal.suggested_ppm;
    out->source = app->cal.track.source;
    parse_int(app->cal.channel, &out->channel);
    out->expected_hz = app->cal.expected_hz;
    out->tune_hz = app->cal.tune_hz;
    out->measurements = app->cal.track.measurements;
    out->sem_ppm = app->cal.track.recent_sem;
    installation_set_id(out->site, app->config.site);
    out->valid = 1;
    return 0;
}

void calibration_restart_residuals(struct app *app) {
    calibration_tracker_reset(&app->cal.track);
    app->cal.started_at = monotonic_seconds();
    /* And in the machine, which would bring them back at its next block. */
    startup_session_corrected(&app->startup.session, app->applied.ppm,
                              app->cal.started_at);
}

/*
 * One line per residual, in the field names `--calibrate` already prints.
 *
 * The same names deliberately: `cal-measure` on stdout and `cal measure` in
 * the log describe one measurement, and two vocabularies for it would mean a
 * grep stops working at the seam between the log and the command line.
 *
 * Every residual rather than a summary, for the reason the headless report
 * gives: the verdict is one bit, and the sequence is what shows whether the
 * scatter is the estimator or the crystal. It is called once per
 * calibration_tracker_observe(), so a block that records nothing logs
 * nothing, and the whole thing costs nothing with the log closed.
 */
void calibration_log_measure(const struct app *app) {
    if (!debug_log_active())
        return;
    debug_log_write("cal",
                    "measure %d observed_ppm %.2f centre_ppm %.2f "
                    "sem_ppm %.2f spread_ppm %.2f source %s quality %.2f",
                    app->cal.track.measurements,
                    calibration_tracker_latest(&app->cal.track),
                    app->cal.track.recent_center, app->cal.track.recent_sem,
                    app->cal.track.recent_spread,
                    calibration_source_name(app->cal.track.source),
                    (double)app->cal.reference_quality);
}

/* What a check said of a correction no longer in force. */
static void forget_health(struct app *app) {
    app->cal.drift_health = CAL_HEALTH_UNKNOWN;
    app->cal.drift_checked_at = 0.0;
    app->cal.drift_notice[0] = '\0';
}

void calibration_correction_moved(struct app *app, double was) {
    /* Nothing measured this one: drop to grey, and stay there if the measured
       number is typed again (ADR-0006). */
    if (app->applied.ppm != was ||
        (app->cal.gsm_valid && app->applied.ppm != app->cal.gsm_ppm))
        forget_health(app);
    /* A reference to another number may still stand beside the one applied, so
       typing that number must not bring it back: a change drops them all. */
    if (app->applied.ppm != was || app->applied.ppm != app->cal.gsm_ppm)
        app->cal.gsm_valid = 0;
    if (app->applied.ppm != was || app->applied.ppm != app->cal.lte_ppm)
        app->cal.lte_valid = 0;
    if (app->applied.ppm != was || app->applied.ppm != app->cal.gps_ppm)
        app->cal.gps_valid = 0;
    /* Residuals measured against the old correction would combine with the new
       one into a suggestion belonging to neither -- and a lock standing on
       them could be recorded. */
    if (app->applied.ppm != was)
        calibration_restart_residuals(app);
}

const char *calibration_save_text(enum calibration_save_result result) {
    switch (result) {
    case CALIBRATION_SAVED:
        return "saved for this receiver and site";
    case CALIBRATION_NOBODY:
        return "applied for this run only: no receiver identity or no site "
               "to save it under";
    case CALIBRATION_SITE_CHANGED:
        return "applied for this run only: the site changed since it was "
               "staged";
    case CALIBRATION_NOT_WRITTEN:
        break;
    }
    return "applied for this run only: the configuration could not be "
           "written";
}

/*
 * Save it as this receiver's calibration profile at this site: a correction
 * belongs to where it was measured **and to the crystal it compensates**
 * (ADR-0018).
 */
static enum calibration_save_result save_profile(
    struct app *app, const struct calibration_lock *lock) {
    struct installation *inst = &app->installation;

    if (strcmp(lock->site, app->config.site) != 0)
        return CALIBRATION_SITE_CHANGED;
    if (!installation_identified(inst) || !inst->site[0])
        return CALIBRATION_NOBODY;
    if (installation_record_ppm(inst, lock->ppm) < 0 ||
        installation_commit(inst, &app->config) < 0)
        return CALIBRATION_NOT_WRITTEN;
    return CALIBRATION_SAVED;
}

enum calibration_save_result calibration_lock_applied(
    struct app *app, const struct calibration_lock *lock, double was) {
    enum calibration_save_result result = save_profile(app, lock);

    /* What was applied and what it replaced. Overwriting a measured
       correction is the most destructive thing this program does to its own
       state, so it leaves a record whichever frontend asked. */
    debug_log_write("cal",
                    "apply %+g ppm (was %+g) source %s measurements %d "
                    "sem_ppm %.2f, %s",
                    lock->ppm, was, calibration_source_name(lock->source),
                    lock->measurements, lock->sem_ppm,
                    calibration_save_text(result));
    app->options.ppm = lock->ppm;
    calibration_restart_residuals(app);
    snprintf(app->cal.status, sizeof(app->cal.status),
             "%+g PPM %s%s", app->applied.ppm, calibration_save_text(result),
             app->cal.running ? "; measuring residual error" : "");

    if (lock->source == CALIBRATION_SOURCE_LTE) {
        app->cal.lte_valid = 1;
        app->cal.lte_ppm = lock->ppm;
        app->cal.lte_earfcn = lock->channel;
    }
    if (lock->source == CALIBRATION_SOURCE_GPS) {
        app->cal.gps_valid = 1;
        app->cal.gps_ppm = lock->ppm;
    }
    /* Green at once only for an FCCH-backed lock; record the calibrated
       channel so drift can be re-checked. A GPS's pulse checks any of them. */
    if (lock->source == CALIBRATION_SOURCE_FCCH) {
        app->cal.gsm_valid = 1;
        app->cal.gsm_expected_hz = lock->expected_hz;
        app->cal.gsm_tune_hz = lock->tune_hz;
        app->cal.gsm_ppm = app->applied.ppm;
        app->cal.gsm_arfcn = lock->channel;
        app->cal.drift_health = CAL_HEALTH_GOOD;
        app->cal.drift_ppm = 0.0;
        app->cal.drift_notice[0] = '\0';
        app->cal.drift_last_check_at = monotonic_seconds();
        app->cal.drift_checked_at = app->cal.drift_last_check_at;
    } else {
        app->cal.gsm_valid = 0;
        forget_health(app);
    }
    return result;
}
