/*
 * What a calibration measures against, and what choosing another one leaves
 * behind: no residual from the old reference (ADR-0004), no scan still
 * running, and the receiver given back.
 */

#include <stdio.h>
#include <string.h>

#include "check.h"
#include "runtime/app.h"
#include "runtime/runtime.h"

static struct app app;
static int returned, started, refuse_rate, refuse_scan;

double monotonic_seconds(void) { return 100.0; }

void calibration_restart_residuals(struct app *a) {
    calibration_tracker_reset(&a->cal.track);
}

void open_calibration(struct app *a) { a->cal.open = 1; }

void calibration_select_technology(struct app *a, int technology) {
    a->cal.technology = technology;
    snprintf(a->cal.channel, sizeof(a->cal.channel), "%s",
             technology ? "6200" : "113");
}

void calibration_select_channel(struct app *a, int channel) {
    snprintf(a->cal.channel, sizeof(a->cal.channel), "%d", channel);
}

int start_calibration(struct app *a) {
    /* Whatever was running has to be over before the next one starts. */
    check_int("nothing is measured meanwhile", a->cal.running, 0);
    check_int("nor scanned", a->bandscan.running || a->cal.lte_scanning, 0);
    check_int("nor kept in the buffer", a->cal.track.recent_count, 0);
    started++;
    a->cal.running = 1;
    return 0;
}

int start_scan(struct app *a) {
    if (refuse_scan) {
        snprintf(a->receiver_error, sizeof(a->receiver_error), "no receiver");
        return -1;
    }
    a->bandscan.running = 1;
    a->bandscan.open = 1;
    return 0;
}

void gsm_scan_stop(struct app *a) { a->bandscan.running = 0; }
static int resumed;
int gsm_resume_inspecting(struct app *a) { (void)a; return ++resumed; }

void scan_stop(struct app *a) { a->lte.scan.running = 0; }

int calibration_borrow(struct app *a, int *acquired) {
    (void)a;
    *acquired = 1;
    return 0;
}

int receiver_return(struct app *a, struct receiver_lease_token *token) {
    (void)token;
    a->applied.sample_rate_hz = 2000000;
    returned++;
    return 0;
}

int retune_receiver_at_rate(struct app *a, uint32_t hz, uint32_t rate,
                            int ppm) {
    (void)hz;
    (void)ppm;
    if (refuse_rate)
        return -1;
    a->applied.sample_rate_hz = rate;
    return 0;
}

int lte_scan_begin(struct app *a, int band, double now) {
    (void)now;
    if (band != 20)
        return -1;
    a->lte.scan.running = 1;
    a->lte.scan.band = 4;
    return 0;
}

const struct lte_band *lte_band_for_number(int number) {
    static const struct lte_band bands[] = { { .band = 20 }, { .band = 3 } };

    return number == 20 ? &bands[0] : number == 3 ? &bands[1] : NULL;
}

static void begin(void) {
    memset(&app, 0, sizeof(app));
    app.receiver_mode = 1;
    app.applied.sample_rate_hz = 2000000;
    returned = started = refuse_rate = refuse_scan = 0;
}

static void test_a_named_channel_is_measured(void) {
    begin();
    check_int("LTE", calibration_measure_on(&app, 1, 3625), 0);
    check_int("opens calibration", app.cal.open, 1);
    check_str("on the channel named", app.cal.channel, "3625");
    check_int("is measuring", app.cal.running, 1);
    app.cal.track.recent_count = 12;
    app.cal.track.stable = 1;
    check_int("then GSM", calibration_measure_on(&app, 0, 0), 0);
    check_str("on its default", app.cal.channel, "113");
    check_int("started twice", started, 2);
    check_int("with no lock left over", app.cal.track.stable, 0);
}

static void test_scans_give_way_to_each_other(void) {
    begin();
    app.cal.track.recent_count = 12;
    app.cal.running = 1;
    check_int("GSM", calibration_scan_gsm(&app), 0);
    check_int("empties the buffer", app.cal.track.recent_count, 0);
    check_int("is not a screen of its own", app.bandscan.open, 0);
    check_int("LTE", calibration_scan_lte(&app, 20), 0);
    check_int("ends the GSM scan", app.bandscan.running, 0);
    check_int("and gives the GSM view its channel back", resumed, 1);
    check_int("and its band is the one shown", app.cal.lte_band, 4);
    check_int("on LTE's rate", (int)app.applied.sample_rate_hz,
              LTE_SAMPLE_RATE_HZ);
    check_int("stop", calibration_stop_measuring(&app), 0);
    check_int("ends the walk", app.lte.scan.running || app.cal.lte_scanning,
              0);
    check_int("gives the rate back", (int)app.applied.sample_rate_hz, 2000000);
}

static void test_a_refusal_keeps_nothing(void) {
    begin();
    check_int("a band out of reach", calibration_scan_lte(&app, 3), -1);
    check_str("is named", app.cal.status,
              "This receiver does not reach LTE band 3");
    check_int("and the rate returned", (int)app.applied.sample_rate_hz,
              2000000);
    refuse_rate = 1;
    check_int("no LTE rate", calibration_scan_lte(&app, 20), -1);
    check_int("no scan", app.cal.lte_scanning, 0);
    refuse_scan = 1;
    check_int("no GSM scan", calibration_scan_gsm(&app), -1);
    check_str("quotes the receiver", app.cal.status, "no receiver");
    app.receiver_mode = 0;
    check_int("a capture", calibration_scan_lte(&app, 20), -1);
}

int main(void) {
    test_a_named_channel_is_measured();
    test_scans_give_way_to_each_other();
    test_a_refusal_keeps_nothing();
    return check_report("choosing what to calibrate against");
}
