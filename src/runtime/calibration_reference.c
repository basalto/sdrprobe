/*
 * Choosing what to calibrate against: a channel somebody names, or a band scan
 * to find one.
 *
 * Changing the reference always empties the residual buffer, because two
 * references in one buffer pass the gate while suggesting a correction that
 * belongs to neither (ADR-0004).
 */

#include <stdio.h>

#include "runtime/app.h"
#include "runtime/runtime.h"

static void forget_measurement(struct app *app) {
    app->cal.expected_hz = 0;
    app->cal.measured_hz = 0.0;
    app->cal.offset_hz = 0.0;
    app->cal.suggested_ppm = app->applied.ppm;
    calibration_restart_residuals(app);
}

/*
 * Stop measuring, or looking for something to measure, and give the receiver
 * back without leaving calibration.
 *
 * An LTE calibration borrowed the sample rate as well as the tuning
 * (ADR-0014), and the lease restores both. A PPM applied while the receiver
 * was borrowed survives, because the restore uses the correction in force.
 */
int calibration_stop_measuring(struct app *app) {
    /* Inside out: a channel scan's claim is nested in this one. */
    if (app->bandscan.walk.running) {
        gsm_scan_stop(app);
        gsm_resume_inspecting(app);
        snprintf(app->cal.status, sizeof(app->cal.status), "Scan stopped");
    }
    if (app->cal.lte_scanning) {
        scan_stop(app);
        app->cal.lte_scanning = 0;
        snprintf(app->cal.status, sizeof(app->cal.status), "Scan stopped");
    }
    if (app->cal.searching) {
        struct startup_session_event ev;

        startup_session_skip(&app->startup.session, &ev);
        startup_release(app);
        app->cal.searching = 0;
        /* What it had measured is not an answer. */
        forget_measurement(app);
        snprintf(app->cal.status, sizeof(app->cal.status), "Search stopped");
    }
    if (receiver_return(app, &app->cal.lease_token) < 0)
        return -1;
    if (app->cal.running) {
        struct startup_session_event ev;

        startup_session_skip(&app->startup.session, &ev);
    }
    app->cal.running = 0;
    return 0;
}

static int begin_reference(struct app *app, int technology) {
    if (!app->cal.open)
        open_calibration(app);
    if (calibration_stop_measuring(app) < 0) {
        snprintf(app->cal.status, sizeof(app->cal.status),
                 "Could not give the receiver back: %.100s",
                 app->receiver_error);
        return -1;
    }
    forget_measurement(app);
    calibration_select_technology(app, technology);
    return 0;
}

int calibration_measure_on(struct app *app, int technology, int channel) {
    if (begin_reference(app, technology) < 0)
        return -1;
    if (channel > 0)
        calibration_select_channel(app, channel);
    return start_calibration(app);
}

int calibration_search(struct app *app) {
    if (begin_reference(app, 0) < 0)
        return -1;
    if (!app->receiver_mode) {
        snprintf(app->cal.status, sizeof(app->cal.status),
                 "Auto needs a live receiver");
        return -1;
    }
    if (startup_begin(app, 1) < 0) {
        snprintf(app->cal.status, sizeof(app->cal.status), "%.150s",
                 app->startup.session.status);
        return -1;
    }
    app->cal.searching = 1;
    calibration_follow(app, &app->startup.session);
    return 0;
}

void calibration_follow(struct app *app,
                        const struct startup_session *s) {
    struct calibration *cal = &app->cal;
    int lte = s->phase == STARTUP_SCAN_LTE || s->phase == STARTUP_MEASURE_LTE ||
              s->earfcn != 0;
    int channel = lte ? (int)s->earfcn : s->arfcn;

    if (channel > 0) {
        if (cal->technology != lte)
            calibration_select_technology(app, lte);
        calibration_select_channel(app, channel);
    }
    cal->expected_hz = s->expected_hz;
    /* Beside a GSM carrier and on an LTE one, as the machine tunes. */
    cal->tune_hz = lte || !s->expected_hz ? s->expected_hz
                                          : s->expected_hz - 400000U;
    cal->measured_hz = s->measured_hz;
    cal->offset_hz = s->offset_hz;
    cal->reference_quality = s->quality;
    cal->peak_dbfs = s->peak_dbfs;
    cal->floor_dbfs = s->floor_dbfs;
    cal->prominence_db = s->prominence_db;
    cal->track = s->track;
    cal->started_at = s->measure_started_at;
    cal->suggested_ppm = s->suggested_ppm;
    snprintf(cal->status, sizeof(cal->status), "%.159s", s->status);
    /* A named channel is measured until it is stopped, and its lock stands. */
    if (!cal->searching)
        return;
    if (startup_session_running(s)) {
        cal->track.stable = 0;
        return;
    }
    cal->searching = 0;
    if (s->phase != STARTUP_LOCKED)
        forget_measurement(app);
}

int calibration_scan_gsm(struct app *app) {
    if (begin_reference(app, 0) < 0)
        return -1;
    if (start_scan(app) < 0) {
        snprintf(app->cal.status, sizeof(app->cal.status), "%.150s",
                 app->receiver_error);
        return -1;
    }
    app->bandscan.autoselect = 0;
    snprintf(app->cal.status, sizeof(app->cal.status),
             "Scanning GSM 900; then pick a channel with a tone");
    return 0;
}

/* On LTE's own grid, like everything else that looks for a cell (ADR-0014). */
int calibration_scan_lte(struct app *app, int band_number) {
    const struct lte_band *band = lte_band_for_number(band_number);
    int acquired;

    if (begin_reference(app, 1) < 0)
        return -1;
    if (!app->receiver_mode) {
        snprintf(app->cal.status, sizeof(app->cal.status),
                 "A band scan needs a live receiver");
        return -1;
    }
    if (calibration_borrow(app, &acquired) < 0 ||
        retune_receiver_at_rate(app, app->applied.frequency_hz,
                                LTE_SAMPLE_RATE_HZ, app->applied.ppm) < 0) {
        calibration_stop_measuring(app);
        snprintf(app->cal.status, sizeof(app->cal.status),
                 "The receiver would not take LTE's 1.92 MS/s: %.100s",
                 app->receiver_error);
        return -1;
    }
    if (!band ||
        lte_scan_begin(app, band_number, LTE_SCAN_FOR_CARRIERS,
                       monotonic_seconds()) < 0) {
        calibration_stop_measuring(app);
        if (band && app->lte.scan.problem[0])
            snprintf(app->cal.status, sizeof(app->cal.status), "%s",
                     app->lte.scan.problem);
        else
            snprintf(app->cal.status, sizeof(app->cal.status),
                     "This receiver does not reach LTE band %d", band_number);
        return -1;
    }
    app->cal.lte_scanning = 1;
    app->cal.lte_band = app->lte.band_index;
    snprintf(app->cal.status, sizeof(app->cal.status),
             "Scanning band %d, about %.0f s for the first pass", band->band,
             lte_scan_first_pass_seconds(band));
    return 0;
}
