#include "check.h"

#include "core/sdr_dsp.h"
#include "runtime/app.h"
#include "runtime/runtime.h"

/*
 * The Calibration tab's own measuring and scanning, on a made-up GSM band and a
 * clock this file turns: what Start and Scan GSM do block by block, until they
 * are stopped.
 */

#define RATE 2000000.0
#define BLOCK_SECONDS 0.065

static struct app app;
static double clock_now;
static int tunings;
static uint32_t refuse_from, refuse_to;
/* What is on the air: one carrier, this far off, with a tone or without. */
static int on_arfcn, with_tone;
static double off_ppm;

double monotonic_seconds(void) { return clock_now; }

int retune_receiver_at_rate(struct app *a, uint32_t hz, uint32_t rate,
                            double ppm) {
    (void)ppm;
    tunings++;
    if (hz >= refuse_from && hz < refuse_to) {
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

/* Everybody else's. */
const struct lte_band *selected_band(const struct app *a) { (void)a; return 0; }
int lte_sib1_give_back(struct app *a) { (void)a; return 0; }
void nr_view_stop(struct app *a) { (void)a; }
void wifi_view_stop(struct app *a) { (void)a; }
void leave_fm(struct app *a) { (void)a; }
void scan_stop(struct app *a) { (void)a; }
void update_lte_scan(struct app *a, double now, int have_block) {
    (void)a; (void)now; (void)have_block;
}
int lte_scan_begin(struct app *a, int band, enum lte_scan_purpose purpose,
                   double now) {
    (void)a; (void)band; (void)purpose; (void)now;
    return -1;
}
int start_gps_calibration(struct app *a) { (void)a; return -1; }
void update_gps_calibration(struct app *a) { (void)a; }
int start_capture_record(struct app *a, const char *name, const char *tech,
                         int arfcn, double offset, double seconds) {
    (void)a; (void)name; (void)tech; (void)arfcn; (void)offset; (void)seconds;
    return -1;
}

/* One block of what the receiver hears where it is, and the loop's pass. */
static void hear(void) {
    double centre = app.applied.frequency_hz;
    double carrier = (GSM900_BASE_HZ + on_arfcn * GSM900_ARFCN_SPACING_HZ) *
                     (1.0 + (off_ppm + app.applied.ppm) / 1e6);
    double tone = carrier + GSM_FCCH_TONE_HZ - centre;
    size_t pairs = 32768, i;

    for (i = 0; i < pairs; i++) {
        double phase = 2.0 * M_PI * fmod(tone * (double)i / RATE, 1.0);
        int on = on_arfcn && with_tone && fabs(tone) < RATE / 2.0;

        app.frame.i_samples[i] = on ? (float)(40.0 * cos(phase)) : 0.0f;
        app.frame.q_samples[i] = on ? (float)(40.0 * sin(phase)) : 0.0f;
    }
    for (i = 0; i < SDR_DSP_FFT_SIZE; i++) {
        double hz = centre + RATE * ((double)i / SDR_DSP_FFT_SIZE - 0.5);

        app.frame.spectrum_average[i] =
            on_arfcn && fabs(hz - carrier) < 90000.0
                ? (float)(-20.0 - 20.0 * fabs(hz - carrier) / 90000.0) : -90.0f;
    }
    app.frame.pair_count = pairs;
    app.frame.spectrum_ready = 1;
    update_scan(&app);
    update_calibration_measurement(&app);
    update_startup(&app, 1);
}

static void run_for(double seconds) {
    double until = clock_now + seconds;

    while (clock_now < until) {
        hear();
        clock_now += BLOCK_SECONDS / 2.0;
        update_startup(&app, 0);        /* a pass with no block */
        clock_now += BLOCK_SECONDS / 2.0;
    }
}

static void begin(void) {
    memset(&app, 0, sizeof(app));
    receiver_lease_reset(&app.lease);
    app.receiver_mode = 1;
    app.applied.frequency_hz = 1090000000;
    app.applied.sample_rate_hz = (uint32_t)RATE;
    app.applied.ppm = 2.0;
    app.device.tune_lower_hz = 50e6;
    app.device.tune_upper_hz = 6e9;
    view_gsm_defaults(&app);
    clock_now = 100.0;
    tunings = 0;
    refuse_from = refuse_to = 0;
    on_arfcn = 40;
    with_tone = 1;
    off_ppm = -5.0;
    open_calibration(&app);
}

static void test_start_measures_until_it_is_stopped(void) {
    int measured;

    begin();
    check_int("Start", calibration_measure_on(&app, CALIBRATE_ON_GSM, 40), 0);
    check_int("beside the channel", (int)app.applied.frequency_hz, 942600000);
    run_for(6.0);
    check_true("it measures", app.cal.track.measurements > 20);
    check_int("but a lock takes longer", app.cal.track.stable, 0);
    run_for(6.0);
    check_int("then it locks", app.cal.track.stable, 1);
    check_int("on the tone", app.cal.track.source, CALIBRATION_SOURCE_FCCH);
    check_close("the error there is", app.cal.track.recent_center, -3.0, 0.05);
    check_close("and the correction for it", app.cal.suggested_ppm, 5.0, 0.05);
    check_int("once a block", app.cal.track.measurements <=
                                  (int)(12.0 / BLOCK_SECONDS) + 2, 1);
    check_true("the line has the tone's hits",
               strstr(app.cal.status, "FCCH hits") != NULL);
    check_true("and the scatter", strstr(app.cal.status, "spread") != NULL);

    measured = app.cal.track.measurements;
    run_for(20.0);
    check_true("and goes on past the lock",
               app.cal.track.measurements > measured + 250);
    check_int("still measuring", app.cal.running, 1);

    check_int("Stop", calibration_stop_measuring(&app), 0);
    check_int("gives the receiver back", (int)app.applied.frequency_hz,
              1090000000);
    measured = app.cal.track.measurements;
    run_for(1.0);
    check_int("and nothing more is measured", app.cal.track.measurements,
              measured);
}

/* Applying it while it runs: what is left over is measured afresh. */
static void test_a_correction_applied_while_it_runs(void) {
    double was;

    begin();
    calibration_measure_on(&app, CALIBRATE_ON_GSM, 40);
    run_for(12.0);
    was = app.applied.ppm;
    app.applied.ppm = app.cal.suggested_ppm;
    calibration_correction_moved(&app, was);
    run_for(1.0);
    check_true("the old residuals are gone",
               app.cal.track.measurements < 20);
    check_int("nor is the lock left", app.cal.track.stable, 0);
    run_for(11.0);
    check_int("it locks again", app.cal.track.stable, 1);
    check_close("with nothing left over", app.cal.track.recent_center, 0.0,
                0.05);
    check_close("on the same correction", app.cal.suggested_ppm, 5.0, 0.05);
}

static void test_a_carrier_without_a_tone_is_its_centroid(void) {
    begin();
    with_tone = 0;
    calibration_measure_on(&app, CALIBRATE_ON_GSM, 40);
    run_for(4.0);
    check_int("the centroid", app.cal.track.source,
              CALIBRATION_SOURCE_CENTROID);
    check_true("is measured", app.cal.track.measurements > 0);
    check_true("with the carrier's level",
               app.cal.peak_dbfs < 0.0f && app.cal.prominence_db > 8.0f);
    check_true("and the line says which",
               strstr(app.cal.status, "centroid") != NULL);
    check_true("with no tone to be sure of",
               strstr(app.cal.status, "conf 0.00") != NULL);
    on_arfcn = 0;
    run_for(1.0);
    check_int("none is none", app.cal.track.measurements, 0);
    check_true("and it says so",
               strstr(app.cal.status, "No isolated GSM carrier") != NULL);
}

static void test_what_cannot_be_measured_says_why(void) {
    begin();
    check_int("no such channel",
              calibration_measure_on(&app, CALIBRATE_ON_GSM, 900), -1);
    check_true("it is named", strstr(app.cal.status, "ARFCN") != NULL);
    check_int("nothing runs", app.cal.running, 0);
    check_int("nor is anything borrowed", receiver_lease_depth(&app.lease), 0);

    refuse_from = 942000000;
    refuse_to = 943000000;
    check_int("a refused tuning",
              calibration_measure_on(&app, CALIBRATE_ON_GSM, 40), -1);
    check_true("is the receiver's word",
               strstr(app.cal.status, "no lock") != NULL);
    check_int("nothing runs", app.cal.running, 0);
    check_int("nor is anything borrowed", receiver_lease_depth(&app.lease), 0);
}

static void test_a_scan_finds_the_channel(void) {
    begin();
    check_int("Scan GSM", calibration_scan_gsm(&app), 0);
    run_for(20.0);
    check_true("it is over", strstr(app.cal.status, "scanned") != NULL);
    check_int("and gave the receiver back", (int)app.applied.frequency_hz,
              1090000000);
    check_int("with no claim left", receiver_lease_depth(&app.lease), 0);
    check_int("sixteen tunings and the way back", tunings, 17);
    check_int("it picks nothing for the reader", app.cal.running, 0);
}

static void test_a_refused_step_is_not_the_end(void) {
    begin();
    refuse_from = 945000000;
    refuse_to = 948000000;
    calibration_scan_gsm(&app);
    run_for(20.0);
    check_true("the scan went on, and says what it missed",
               strstr(app.cal.status, "no lock") != NULL &&
                   strstr(app.cal.status, "scanned") != NULL);
    check_int("to the end", tunings, 17);

    begin();
    refuse_from = 0;
    refuse_to = 2000000000;
    check_int("refused everywhere, it does not begin",
              calibration_scan_gsm(&app), -1);
    check_true("and says why", strstr(app.cal.status, "no lock") != NULL);
    check_int("with no claim left", receiver_lease_depth(&app.lease), 0);
}

/* Scan pressed again while one runs, by a receiver that now takes nothing but
   the way back. */
static void test_a_rescan_refused_everywhere_goes_back(void) {
    begin();
    close_calibration(&app);
    start_scan(&app);
    run_for(3.0);
    check_true("it has moved", app.applied.frequency_hz < 1000000000);
    refuse_to = 1000000000;
    check_int("refused", start_scan(&app), -1);
    check_int("it is back where it was", (int)app.applied.frequency_hz,
              1090000000);
    check_int("with no claim left", receiver_lease_depth(&app.lease), 0);
}

/* What is refused before it begins leaves the last scan on the chart. */
static void test_a_rate_too_low_changes_nothing(void) {
    begin();
    close_calibration(&app);
    start_scan(&app);
    run_for(15.0);
    check_int("a channel is chosen", app.gsm.selected_arfcn, 40);
    app.applied.sample_rate_hz = 500000;
    tunings = 0;
    check_int("refused", start_scan(&app), -1);
    check_true("for the rate",
               strstr(app.receiver_error, "sample rate") != NULL);
    check_int("nothing moved", tunings, 0);
    check_int("the channel is still chosen", app.gsm.selected_arfcn, 40);
    check_true("and its level still there",
               app.bandscan.walk.power[40] > SCAN_SENTINEL_DBFS);
}

/* A recorded cell, a block at a time and round again. */
static int hear_cell(FILE *f) {
    static unsigned char raw[2 * SIGNAL_FRAME_PAIRS];
    size_t i;

    if (fread(raw, 1, sizeof(raw), f) != sizeof(raw)) {
        rewind(f);
        if (fread(raw, 1, sizeof(raw), f) != sizeof(raw))
            return 0;
    }
    for (i = 0; i < SIGNAL_FRAME_PAIRS; i++) {
        app.frame.i_samples[i] = (float)raw[2 * i] - 127.5f;
        app.frame.q_samples[i] = (float)raw[2 * i + 1] - 127.5f;
    }
    app.frame.pair_count = SIGNAL_FRAME_PAIRS;
    app.frame.spectrum_ready = 1;
    update_calibration_measurement(&app);
    update_startup(&app, 1);
    clock_now += SIGNAL_FRAME_PAIRS / LTE_SAMPLE_RATE_HZ;
    return 1;
}

static void test_start_on_an_lte_channel(void) {
    FILE *f = fopen("testfiles/lte_b20_pci28.bin", "rb");

    begin();
    check_int("no such channel",
              calibration_measure_on(&app, CALIBRATE_ON_LTE, 99999), -1);
    check_int("nothing is borrowed", receiver_lease_depth(&app.lease), 0);

    on_arfcn = 0;
    check_int("Start", calibration_measure_on(&app, CALIBRATE_ON_LTE, 6200),
              0);
    check_int("on the carrier", (int)app.applied.frequency_hz, 796000000);
    check_int("at LTE's rate", (int)app.applied.sample_rate_hz,
              (int)LTE_SAMPLE_RATE_HZ);
    run_for(0.5);
    check_int("silence is no measurement", app.cal.track.measurements, 0);
    check_true("and it says so",
               strstr(app.cal.status, "No 4G cell") != NULL);
    if (f) {
        double until = clock_now + 12.0;

        while (clock_now < until && hear_cell(f))
            ;
        check_int("a cell locks", app.cal.track.stable, 1);
        check_int("as a cell", app.cal.track.source, CALIBRATION_SOURCE_LTE);
        check_true("named", strstr(app.cal.status, "LTE cell 28") != NULL);
        check_int("and is still measured", app.cal.running, 1);
        fclose(f);
    } else {
        printf("    skip  testfiles/lte_b20_pci28.bin is not here\n");
    }
    check_int("Stop", calibration_stop_measuring(&app), 0);
    check_int("gives back the rate", (int)app.applied.sample_rate_hz,
              (int)RATE);
    check_int("and the tuning", (int)app.applied.frequency_hz, 1090000000);
}

int main(void) {
    test_start_measures_until_it_is_stopped();
    test_a_correction_applied_while_it_runs();
    test_a_carrier_without_a_tone_is_its_centroid();
    test_what_cannot_be_measured_says_why();
    test_a_scan_finds_the_channel();
    test_a_refused_step_is_not_the_end();
    test_a_rescan_refused_everywhere_goes_back();
    test_a_rate_too_low_changes_nothing();
    test_start_on_an_lte_channel();
    return check_report("the Calibration tab's Start and Scan GSM, block by block");
}
