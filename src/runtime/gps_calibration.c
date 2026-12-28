#include <stdio.h>
#include <string.h>

#include "runtime/app.h"
#include "runtime/calibration_gate.h"
#include "runtime/debug_log.h"
#include "runtime/gps_reference.h"
#include "runtime/runtime.h"

/*
 * Calibrating against the GPS's pulse.
 *
 * Apart from `calibration_runtime.c` so its check needs no cell search and no
 * tone detector. The receiver is not borrowed: the pulse is timed on its clock,
 * and what it is tuned to does not come into it.
 */

int start_gps_calibration(struct app *app) {
    struct device_clock clock;

    if (device_clock_status(&app->source, &clock) < 0 || !clock.has_pulse) {
        snprintf(app->cal.status, sizeof(app->cal.status),
                 "This receiver has no GPS pulse to measure against");
        return -1;
    }
    memset(&app->cal.gps, 0, sizeof(app->cal.gps));
    calibration_tracker_init(&app->cal.track);
    app->cal.track.source = CALIBRATION_SOURCE_GPS;
    app->cal.reference_quality = 0.0f;
    app->cal.started_at = monotonic_seconds();
    app->cal.running = 1;
    debug_log_write("cal", "begin gps applied_ppm %g", app->applied.ppm);
    snprintf(app->cal.status, sizeof(app->cal.status),
             "Waiting for the GPS's pulse");
    return 0;
}

/* One look at the pulse. */
void update_gps_calibration(struct app *app) {
    struct calibration *cal = &app->cal;
    double now = monotonic_seconds();
    struct device_clock clock;
    enum gps_reading reading;
    double crystal_ppm = 0.0;

    if (now < cal->gps.ask_at)
        return;
    memset(&clock, 0, sizeof(clock));
    device_clock_status(&app->source, &clock);
    reading = gps_reference_observe(&cal->gps, &clock, now, &crystal_ppm);
    cal->gps.ask_at = now + (reading == GPS_READING_SILENT
                                 ? GPS_REFERENCE_RETRY_SECONDS
                                 : GPS_REFERENCE_INTERVAL_SECONDS);
    cal->reference_quality = gps_reading_usable(reading) ? 1.0f : 0.0f;
    /* What comes back after a gap is a new run: kept, the old pulses would lock
       again on the first look, however long ago they were. */
    if (!gps_reading_usable(reading)) {
        calibration_restart_residuals(app);
        cal->suggested_ppm = app->applied.ppm;
    }
    if (reading == GPS_READING_MEASURED) {
        calibration_tracker_use(&cal->track, CALIBRATION_SOURCE_GPS);
        calibration_tracker_observe(
            &cal->track,
            gps_reference_residual(app->applied.ppm, crystal_ppm));
        calibration_log_measure(app);
        cal->suggested_ppm = calibration_suggested_ppm(app->applied.ppm,
                                                       &cal->track);
    }
    cal->track.stable = calibration_is_stable(
        now - cal->started_at, cal->track.measurements,
        cal->track.recent_count, cal->track.recent_sem, cal->track.source,
        cal->reference_quality);
    if (reading == GPS_READING_SILENT)
        snprintf(cal->status, sizeof(cal->status),
                 "The GPS is not answering");
    else if (reading == GPS_READING_NO_FIX)
        snprintf(cal->status, sizeof(cal->status),
                 "The GPS has no fix yet (%d satellites in use); it needs a "
                 "clear view of the sky", clock.gps_satellites);
    else if (reading == GPS_READING_NO_PULSE)
        snprintf(cal->status, sizeof(cal->status),
                 "The GPS has a fix and its pulse is not arriving");
    else if (!cal->track.measurements)
        snprintf(cal->status, sizeof(cal->status),
                 "Waiting for the GPS's pulse");
    else
        snprintf(cal->status, sizeof(cal->status),
                 "%s (GPS pulse): %d pulses, +/- %.2f PPM, crystal %+.2f PPM, "
                 "suggested %+g PPM",
                 cal->track.stable ? "Stable lock" : "Acquiring",
                 cal->track.measurements, cal->track.recent_sem,
                 app->applied.ppm - cal->track.recent_center,
                 cal->suggested_ppm);
}
