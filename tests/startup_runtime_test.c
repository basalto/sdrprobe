#include "check.h"

#include "runtime/app.h"
#include "runtime/runtime.h"

/*
 * The adapter around the search for a calibration reference, with the real
 * machine behind it: that a tuning the receiver refuses leads somewhere, and
 * which LTE band is walked when GSM has nothing.
 */

static struct app app;
static double clock_now;
static int refused;
static uint32_t refuse_from, refuse_to, refuse_rate;

static const struct lte_band BAND20 = { .band = 20, .earfcn_low = 6150,
                                        .earfcn_high = 6449 };

double monotonic_seconds(void) { return clock_now; }

void debug_log_write(const char *keyword, const char *fmt, ...) {
    (void)keyword; (void)fmt;
}

const struct lte_band *selected_band(const struct app *a) {
    (void)a;
    return &BAND20;
}

int retune_receiver_at_rate(struct app *a, uint32_t hz, uint32_t rate,
                            double ppm) {
    (void)ppm;
    if ((hz >= refuse_from && hz < refuse_to) || rate == refuse_rate) {
        refused++;
        snprintf(a->receiver_error, sizeof(a->receiver_error), "no lock");
        return -1;
    }
    a->applied.frequency_hz = hz;
    a->applied.sample_rate_hz = rate;
    return 0;
}

int retune_receiver(struct app *a, uint32_t hz, double ppm) {
    return retune_receiver_at_rate(a, hz, a->applied.sample_rate_hz, ppm);
}

/* The page's half, which is calibration_reference_test.c's. */
void calibration_follow(struct app *a, const struct startup_session *s) {
    if (!startup_session_running(s))
        a->cal.searching = 0;
}

void calibration_log_measure(const struct app *a) { (void)a; }

/* A search over an empty band, with no blocks, for this long. */
static void search(double seconds) {
    double until;

    memset(&app, 0, sizeof(app));
    refused = 0;
    receiver_lease_reset(&app.lease);
    clock_now = 10.0;
    app.receiver_mode = 1;
    app.applied.sample_rate_hz = 2000000;
    app.applied.frequency_hz = 1000000000;
    app.device.tune_lower_hz = 50e6;
    app.device.tune_upper_hz = 6e9;
    check_int("began", startup_begin(&app, 1), 0);
    app.cal.searching = 1;
    for (until = clock_now + seconds; clock_now < until && app.cal.searching;
         clock_now += 0.05)
        update_startup(&app, 0);
}

static void test_a_refused_tuning_does_not_stop_the_search(void) {
    refuse_from = 940000000;
    refuse_to = 950000000;
    search(40.0);
    check_true("some were refused", refused > 1);
    check_int("and it went on, to LTE", app.startup.session.phase,
              STARTUP_SCAN_LTE);

    refuse_from = 0;
    refuse_to = 950000000;
    search(40.0);
    check_true("nor when the first is, and the last", refused > 1);
    check_int("but LTE ends at its first", app.startup.session.reason,
              STARTUP_REASON_NO_TUNE);
    refuse_from = refuse_to = 0;
}

/* The rate is refused at every channel alike, so there is nothing to walk. */
static void test_no_lte_rate_ends_it_with_a_reason(void) {
    refuse_rate = (uint32_t)LTE_SAMPLE_RATE_HZ;
    search(40.0);
    check_int("over", app.startup.session.phase, STARTUP_FAILED);
    check_int("because it would not tune", app.startup.session.reason,
              STARTUP_REASON_NO_TUNE);
    check_true("in the receiver's words",
               strstr(app.startup.session.status, "no lock") != NULL);
    check_int("asked once", refused, 1);
    check_int("the receiver is given back", receiver_lease_depth(&app.lease),
              0);
    check_int("where it was", (int)app.applied.frequency_hz, 1000000000);
    refuse_rate = 0;
}

static void test_the_band_is_the_one_picked(void) {
    search(40.0);
    check_int("LTE", app.startup.session.phase, STARTUP_SCAN_LTE);
    check_int("in that band", app.startup.session.band->band, 20);
    check_int("at its rate", (int)app.applied.sample_rate_hz,
              (int)LTE_SAMPLE_RATE_HZ);
}

int main(void) {
    test_a_refused_tuning_does_not_stop_the_search();
    test_no_lte_rate_ends_it_with_a_reason();
    test_the_band_is_the_one_picked();
    return check_report("the search for a reference, moving a receiver");
}
