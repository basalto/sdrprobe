#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "fake_backend.h"

#include "runtime/app.h"
#include "runtime/calibration_gate.h"
#include "runtime/runtime.h"

#include <string.h>

/*
 * Calibrating on the GPS's pulse, from Start to a lock and through the GPS
 * going away. The crystal is the B210's: 3.64 ppm slow, so a second of its
 * own clock is 999996360 ns long.
 */
#define SECOND_NS 999996360LL

static struct app app;
static double clock_now;

double monotonic_seconds(void) { return clock_now; }

static struct device_clock *gps(void) {
    return &fake_backend_state()->clock;
}

static void begin(double applied_ppm) {
    memset(&app, 0, sizeof(app));
    clock_now = 1000.0;
    app.source.backend = fake_backend();
    app.source.backend->open(&app.source, 0, &app.device);
    app.applied.ppm = applied_ppm;
    app.cal.open = 1;
    fake_backend_state()->has_clock = 1;
    gps()->has_gps = gps()->gps_answered = gps()->has_pulse = 1;
    gps()->gps_fix = 1;
    gps()->gps_satellites = 4;
    gps()->pulse_at = 5000000000LL;
}

/* Four looks a second, as the loop gives it, with or without a pulse. */
static void run(int seconds, int pulses) {
    int i;

    for (i = 0; i < seconds * 4; i++) {
        clock_now += 0.25;
        if (pulses && i % 4 == 0)
            gps()->pulse_at += SECOND_NS;
        update_gps_calibration(&app);
    }
}

static void test_a_lock(void) {
    begin(0);
    check_int("it starts", start_gps_calibration(&app), 0);
    run(20, 1);
    check_int("not in twenty pulses", app.cal.track.stable, 0);
    run(20, 1);
    check_int("but in forty", app.cal.track.stable, 1);
    check_int("by the pulse", app.cal.track.source, CALIBRATION_SOURCE_GPS);
    check_close("what is left uncorrected", app.cal.track.recent_center,
                3.64, 1e-6);
    check_close("and what would correct it", app.cal.suggested_ppm, -3.64,
                1e-9);

    begin(-4);
    start_gps_calibration(&app);
    run(40, 1);
    check_close("corrected in part, it suggests the same",
                app.cal.suggested_ppm, -3.64, 1e-9);

    begin(-3.64);
    start_gps_calibration(&app);
    run(40, 1);
    check_close("and corrected in full", app.cal.suggested_ppm, -3.64, 1e-9);
    check_close("nothing is left", app.cal.track.recent_center, 0.0, 0.006);
}

static void test_no_gps_does_not_start(void) {
    begin(0);
    fake_backend_state()->has_clock = 0;
    check_int("no clock to ask", start_gps_calibration(&app), -1);
    begin(0);
    gps()->has_pulse = 0;
    check_int("no pulse to time", start_gps_calibration(&app), -1);
    check_int("so nothing runs", app.cal.running, 0);
}

/* What came before the gap was measured on a crystal that has had time to
   warm, however long the gap was. */
static void a_gap_starts_over(const char *what, const char *says) {
    check_msg(!app.cal.track.stable, "%s: the lock stands\n", what);
    check_msg(app.cal.track.measurements == 0, "%s: %d pulses are kept\n",
              what, app.cal.track.measurements);
    check_msg(app.cal.suggested_ppm == app.applied.ppm,
              "%s: it still suggests %+g\n", what, app.cal.suggested_ppm);
    check_msg(strstr(app.cal.status, says) != NULL, "%s: it says \"%s\"\n",
              what, app.cal.status);
    clock_now += 7200.0;
    gps()->has_gps = gps()->gps_answered = gps()->has_pulse = 1;
    gps()->gps_fix = 1;
    run(20, 1);
    check_msg(!app.cal.track.stable, "%s: locked again too soon\n", what);
    run(20, 1);
    check_msg(app.cal.track.stable, "%s: it does not lock again\n", what);
}

static void test_a_gap_starts_over(void) {
    begin(0);
    start_gps_calibration(&app);
    run(40, 1);
    gps()->gps_fix = 0;
    run(1, 1);
    a_gap_starts_over("the fix is lost", "no fix");

    begin(0);
    start_gps_calibration(&app);
    run(40, 1);
    run(2, 0);
    check_int("a pulse late by a second or two is waited for",
              app.cal.track.stable, 1);
    run(3, 0);
    a_gap_starts_over("the pulse stops", "not arriving");

    begin(0);
    start_gps_calibration(&app);
    run(40, 1);
    gps()->gps_answered = 0;
    run(1, 1);
    a_gap_starts_over("the GPS goes silent", "not answering");
}

int main(void) {
    test_a_lock();
    test_no_gps_does_not_start();
    test_a_gap_starts_over();
    return check_report("calibrating on the GPS's pulse, and losing it");
}
