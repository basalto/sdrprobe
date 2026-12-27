#define _POSIX_C_SOURCE 200809L

#include "check.h"

#include "runtime/app.h"
#include "runtime/runtime.h"

#include <string.h>

/*
 * The decode views' controls as a browser asks for them: which act, which
 * refuse, and that a refusal says why. The receiver is stood in for and writes
 * down where it was sent.
 */

/* Nine megabytes: never a stack local. */
static struct app app;
static uint32_t tuned;
static int refuse;
static int scan_stopped;
static char error[160];

int retune_receiver(struct app *a, uint32_t frequency, int ppm) {
    (void)ppm;
    if (refuse) {
        snprintf(a->receiver_error, sizeof(a->receiver_error), "no such tune");
        return -1;
    }
    tuned = frequency;
    a->applied.frequency_hz = frequency;
    return 0;
}

int fm_tune(struct app *a, double hz) {
    return retune_receiver(a, (uint32_t)hz, 0);
}

void fm_scan_stop(struct app *a) {
    a->fm.scan.running = 0;
    scan_stopped = 1;
}

int srd_tune(struct app *a, uint32_t hz) {
    return retune_receiver(a, hz, 0);
}

int srd_tune_arrow(struct app *a, int direction) {
    return retune_receiver(a, srd_tune_step(a->applied.frequency_hz,
                                            a->applied.sample_rate_hz,
                                            direction), 0);
}

static void begin(enum decode_kind kind) {
    memset(&app, 0, sizeof(app));
    app.tab = TAB_DECODE;
    app.decode = kind;
    app.receiver_mode = 1;
    app.applied.frequency_hz = 434000000;
    app.applied.sample_rate_hz = 2000000;
    app.device.tune_lower_hz = 24000000.0;
    app.device.tune_upper_hz = 1766000000.0;
    tuned = 0;
    refuse = 0;
    scan_stopped = 0;
    error[0] = '\0';
}

static void test_fm_takes_a_frequency_in_its_band(void) {
    begin(DECODE_FM);
    check_int("89.5 MHz", decode_fm_tune(&app, 89500000, error,
                                         sizeof(error)), 0);
    check_true("is where it goes", tuned == 89500000);
    tuned = 0;
    check_int("below the band", decode_fm_tune(&app, 75999999, error,
                                               sizeof(error)), -1);
    check_str("it names the band", error,
              "FM takes a frequency from 76 to 108 MHz");
    check_int("above it", decode_fm_tune(&app, 108000001, error,
                                         sizeof(error)), -1);
    check_true("and nothing moved", tuned == 0);

    app.fm.scan.running = 1;
    check_int("during a scan", decode_fm_tune(&app, 89500000, error,
                                              sizeof(error)), 0);
    check_int("the scan ends", scan_stopped, 1);
    refuse = 1;
    check_int("a receiver that will not", decode_fm_tune(&app, 89500000, error,
                                                         sizeof(error)), -1);
    check_str("is quoted", error, "no such tune");
}

static void test_srd_walks_its_allocation(void) {
    begin(DECODE_SRD);
    check_int("up", decode_srd_step(&app, 1, error, sizeof(error)), 0);
    check_true("is half a span", tuned == 435000000);
    check_int("a typed one may leave the allocation",
              decode_srd_tune(&app, 868000000, error, sizeof(error)), 0);
    check_int("but not the tuner", decode_srd_tune(&app, 2000000000u, error,
                                                   sizeof(error)), -1);
    check_str("it names the reach", error, "this receiver tunes 24 to 1766 MHz");
    check_int("home", decode_srd_home(&app, error, sizeof(error)), 0);
    check_true("is 434 MHz", tuned == SRD_CENTER_HZ);
}

static void test_adsb_goes_home(void) {
    begin(DECODE_ADSB);
    check_int("home", decode_adsb_home(&app, error, sizeof(error)), 0);
    check_true("is 1090 MHz", tuned == DEFAULT_FREQUENCY);
}

/* A view that is not up has borrowed nothing, and a capture has nothing to
   borrow. */
static void test_a_view_without_the_receiver_refuses(void) {
    begin(DECODE_FM);
    check_int("another view's control",
              decode_srd_step(&app, 1, error, sizeof(error)), -1);
    check_true("says which", strstr(error, "SRD") != NULL);
    app.cal.open = 1;
    check_int("under an overlay", decode_fm_tune(&app, 89500000, error,
                                                 sizeof(error)), -1);
    begin(DECODE_ADSB);
    app.receiver_mode = 0;
    check_int("on a capture", decode_adsb_home(&app, error, sizeof(error)), -1);
    check_true("says so", strstr(error, "capture") != NULL);
    check_true("and nothing moved", tuned == 0);
}

int main(void) {
    test_fm_takes_a_frequency_in_its_band();
    test_srd_walks_its_allocation();
    test_adsb_goes_home();
    test_a_view_without_the_receiver_refuses();
    return check_report("the decode views' controls, asked for by name");
}
