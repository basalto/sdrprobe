/*
 * The Calibration tab: opening and closing it, what it is pointed at, and
 * starting a measurement. The measuring is `startup_session.h`'s, driven by
 * `update_startup()`, and the lock gate is there with it.
 */

#include <stdio.h>
#include <string.h>

#include "core/hertz.h"
#include "runtime/app.h"
#include "runtime/debug_log.h"
#include "runtime/runtime.h"

/* The scan picks a channel and calibration measures it, so selecting one fills
   in calibration's channel field. A function rather than a reach into that
   buffer: the format calibration parses is its own business. */
void calibration_select_channel(struct app *app, int arfcn) {
    snprintf(app->cal.channel, sizeof(app->cal.channel), "%d", arfcn);
    app->cal.channel_length = (int)strlen(app->cal.channel);
}

/*
 * Choose a technology, with everything that entails: the channel it defaults
 * to and the instruction that names it.
 *
 * One path, because there are two callers -- the button and opening the
 * overlay already on 4G -- and when the button's side effects lived inline the
 * second one showed the LTE arrangement under "Select GSM 900 ARFCN 1-124".
 */
void calibration_select_technology(struct app *app, int technology) {
    app->cal.technology = technology;
    if (technology == CALIBRATE_ON_LTE) {
        snprintf(app->cal.channel, sizeof(app->cal.channel), "6200");
        snprintf(app->cal.status, sizeof(app->cal.status),
                 "Pick a band and Scan, or type an EARFCN, then press Start");
    } else if (technology == CALIBRATE_ON_GSM) {
        snprintf(app->cal.channel, sizeof(app->cal.channel), "113");
        snprintf(app->cal.status, sizeof(app->cal.status),
                 "Select GSM 900 ARFCN 1-124, then press Start");
    } else {
        app->cal.channel[0] = '\0';
        snprintf(app->cal.status, sizeof(app->cal.status),
                 "Measures the crystal against the GPS's pulse");
    }
    app->cal.channel_length = (int)strlen(app->cal.channel);
}

static int calibrating(const struct app *app) {
    return app->cal.open;
}

/*
 * Calibration takes the receiver once, whichever phase takes it first: a band
 * scan looking for something worth measuring against, or the measurement
 * itself. `acquired` says whether this call was the one that took it, so a
 * refused retune cancels only a claim it created.
 */
int calibration_borrow(struct app *app, int *acquired) {
    *acquired = 0;
    if (receiver_lease_token_active(&app->cal.lease_token))
        return 0;
    if (receiver_borrow(app, &app->cal.lease_token, calibrating) < 0)
        return -1;
    *acquired = 1;
    return 0;
}

/*
 * Measure the channel in the field, with the machine Auto and `--calibrate`
 * use, until somebody stops it.
 *
 * The centroid is allowed, as it is for `--calibrate gsm`: a reader is watching
 * every reading, and one that keeps moving between bursts is worth having.
 */
int start_calibration(struct app *app) {
    struct startup_session *s = &app->startup.session;
    struct startup_session_event ev;
    double now = monotonic_seconds();
    int channel, acquired, began;

    if (app->cal.technology == CALIBRATE_ON_GPS)
        return start_gps_calibration(app);
    if (parse_int(app->cal.channel, &channel) < 0 || channel < 0)
        channel = 0;
    if (app->cal.technology == CALIBRATE_ON_GSM &&
        app->applied.sample_rate_hz < 1000000U) {
        snprintf(app->cal.status, sizeof(app->cal.status),
                 "GSM calibration requires a sample rate of at least 1 MS/s");
        return -1;
    }
    began = app->cal.technology == CALIBRATE_ON_LTE
                ? startup_session_measure_lte(s, (unsigned int)channel,
                                              app->applied.ppm, now, &ev)
                : startup_session_measure_gsm(s, channel, app->applied.ppm, 1,
                                              now, &ev);
    if (began < 0) {
        snprintf(app->cal.status, sizeof(app->cal.status), "%.150s",
                 s->status);
        return -1;
    }
    s->keep_measuring = 1;
    if (calibration_borrow(app, &acquired) < 0) {
        startup_session_skip(s, &ev);
        snprintf(app->cal.status, sizeof(app->cal.status),
                 "Could not take the receiver: %.100s", app->receiver_error);
        return -1;
    }
    startup_obey(app, s, &ev);
    if (!startup_session_running(s)) {
        snprintf(app->cal.status, sizeof(app->cal.status), "%.150s",
                 s->status);
        if (acquired)
            receiver_lease_cancel(&app->lease, &app->cal.lease_token);
        return -1;
    }
    app->cal.running = 1;
    calibration_follow(app, s);
    debug_log_write("cal", "begin %s %d expected_hz %" PRIhertz " applied_ppm %g",
                    app->cal.technology == CALIBRATE_ON_LTE ? "lte earfcn"
                                                            : "gsm arfcn",
                    channel, app->cal.expected_hz, app->applied.ppm);
    return 0;
}

void close_calibration(struct app *app) {
    if (calibration_stop_measuring(app) < 0)
        return;
    app->cal.open = 0;
}

int close_overlays(struct app *app) {
    app->set.open = 0;
    app->gps.open = 0;
    if (app->cal.open)
        close_calibration(app);
    return app->cal.open ? -1 : 0;
}

void open_calibration(struct app *app) {
    lte_sib1_give_back(app);
    nr_view_stop(app);
    wifi_view_stop(app);
    leave_fm(app);
    app->cal.open = 1;
    app->cal.running = 0;
    app->cal.technology = 0;
    app->cal.band = 0;
    snprintf(app->cal.channel, sizeof(app->cal.channel),
             "113");
    app->cal.channel_length = 3;
    app->cal.expected_hz = 0;
    calibration_tracker_init(&app->cal.track);
    app->cal.reference_quality = 0.0f;
    gsm_scan_stop(app);
    app->cal.measured_hz = 0.0;
    app->cal.offset_hz = 0.0;
    app->cal.suggested_ppm = app->applied.ppm;
    snprintf(app->cal.status, sizeof(app->cal.status),
             "Select GSM 900 ARFCN 1-124, then press Start");
}

const struct lte_band *cal_selected_band(const struct app *app) {
    int bands[LTE_BANDS_MAX];
    int count = view_lte_bands(app, bands);
    int index = app->cal.lte_band;

    if (count <= 0)
        return NULL;
    if (index < 0 || index >= count)
        index = 0;
    return lte_band_for_number(bands[index]);
}

/*
 * The 4G scan: the same walk the LTE decode view does, driven from here.
 *
 * Reusing it rather than writing a second one is the point -- the coarse-to-
 * fine order, the repeated looks, the confirmation pass and the ghost
 * suppression were all earned against real signals, and a calibration scan
 * that quietly did something simpler would find different cells than the
 * decode view does on the same band.
 */
static void update_lte_calibration_scan(struct app *app) {
    if (!app->cal.lte_scanning)
        return;
    update_lte_scan(app, monotonic_seconds(), 1);
    if (lte_scan_session_running(&app->lte.scan)) {
        const struct lte_band *band =
            cal_selected_band(app);
        snprintf(app->cal.status, sizeof(app->cal.status),
                 "Scanning band %d: %d of %d channels, %d cells so far",
                 band ? band->band : 0, app->lte.scan.candidate + 1,
                 app->lte.scan.total, app->lte.scan.found_count);
        return;
    }
    app->cal.lte_scanning = 0;
    if (app->lte.scan.problem[0]) {
        snprintf(app->cal.status, sizeof(app->cal.status), "%s",
                 app->lte.scan.problem);
        return;
    }
    snprintf(app->cal.status, sizeof(app->cal.status),
             app->lte.scan.found_count > 0
                 ? "%d cells found -- pick one to calibrate against"
                 : "No cells found in that band",
             app->lte.scan.found_count);
}

/* A band scan looking for something to measure, or a GPS's pulse. A channel is
   measured by update_startup(). */
void update_calibration_measurement(struct app *app) {
    if (!app->cal.open)
        return;
    if (app->cal.lte_scanning)
        update_lte_calibration_scan(app);
    else if (app->cal.running && app->cal.technology == CALIBRATE_ON_GPS)
        update_gps_calibration(app);
}
