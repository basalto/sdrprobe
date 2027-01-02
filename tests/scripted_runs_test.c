#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

#include "check.h"
#include "wifi_air.h"
#include "fake_backend.h"

#include "model/lte_view_model.h"
#include "model/nr_view_model.h"
#include "runtime/app.h"
#include "runtime/debug_log.h"
#include "runtime/decode_view.h"
#include "runtime/frame_advance.h"
#include "runtime/runtime.h"
#include "server/viewer_session.h"

#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include <unistd.h>

/*
 * Every scripted run, whole, on a receiver that fails part of the way or will
 * not tune: whether each says what it had got to, and whether what it exits
 * with agrees. The program is all here but its server and its `main()`, so what
 * every scan of a view tells its claim on the receiver is asked here too.
 */

static struct app app;
static struct device_backend backend;
static atomic_int blocks_left, stopping;
static char printed[65536];

/* Not one of these. */
int viewer_session_run(struct app *a) { (void)a; return -1; }

/* Noise, far faster than a receiver has it, until there is none left. */
static int noise_stream(struct device_session *s, device_block_fn cb,
                        void *ctx, uint32_t length) {
    static unsigned char block[SAMPLE_BLOCK_BYTES_MAX];
    const struct timespec pause = { 0, 2000000L };
    unsigned random = 1;
    uint32_t i;

    (void)s;
    for (i = 0; i < length; i++) {
        random = random * 1103515245u + 12345u;
        block[i] = (unsigned char)(112 + (random >> 16) % 32);
    }
    while (!atomic_load(&stopping)) {
        if (atomic_fetch_sub(&blocks_left, 1) <= 0)
            return -1;
        cb(ctx, block, length);
        nanosleep(&pause, NULL);
    }
    atomic_store(&stopping, 0);
    return 0;
}

static int noise_stop(struct device_session *s) {
    (void)s;
    atomic_store(&stopping, 1);
    return 0;
}

/* A receiver that reaches what an LTE and a 5G scan ask for, with this many
   blocks in it. */
static void plug_in(int blocks) {
    memset(&app, 0, sizeof(app));
    backend = *fake_backend();
    backend.stream = noise_stream;
    backend.stop = noise_stop;
    atomic_store(&blocks_left, blocks);
    atomic_store(&stopping, 0);
    acquisition_init(&app.acq);
    app.source.backend = &backend;
    backend.open(&app.source, 0, &app.device);
    app.device.tune_upper_hz = 6e9;
    app.device.rate_max_hz = 61440000;
    app.receiver_mode = 1;
    receiver_lease_reset(&app.lease);
    view_gsm_defaults(&app);
    view_lte_defaults(&app);
    view_survey_defaults(&app);
    app.applied.frequency_hz = 100000000;
    app.applied.sample_rate_hz = 2000000;
}

static void unplug(void) {
    if (app.acq.worker_started) {
        request_worker_stop(&app.acq);
        atomic_store(&stopping, 1);
        pthread_join(app.acq.worker, NULL);
    }
    acquisition_destroy(&app.acq);
}

/* What `main()` does around it, with what it prints kept. */
static int run(void) {
    FILE *kept = tmpfile();
    int out, err, result;
    size_t got;

    fflush(stdout);
    fflush(stderr);
    out = dup(STDOUT_FILENO);
    err = dup(STDERR_FILENO);
    dup2(fileno(kept), STDOUT_FILENO);
    dup2(fileno(kept), STDERR_FILENO);
    result = run_headless(&app);
    fflush(stdout);
    fflush(stderr);
    dup2(out, STDOUT_FILENO);
    dup2(err, STDERR_FILENO);
    close(out);
    close(err);
    unplug();
    rewind(kept);
    got = fread(printed, 1, sizeof(printed) - 1, kept);
    printed[got] = '\0';
    fclose(kept);
    return result;
}

static void check_run(const char *what, int exits, const char *says) {
    int result = run();

    check_msg(result == exits, "%s: exits %d, not %d\n", what, result, exits);
    check_msg(strstr(printed, says) != NULL, "%s: does not say \"%s\" in:\n%s",
              what, says, printed);
}

static void gps_with_a_fix(void) {
    struct fake_device *f = fake_backend_state();

    f->has_clock = 1;
    f->clock.external = f->clock.locked = 1;
    f->clock.has_gps = f->clock.gps_answered = f->clock.gps_fix = 1;
    f->clock.has_pulse = 1;
}

/* At the rate options.c gives it. */
static void as_lte_scan(void) {
    app.options.run = RUN_LTE_SCAN;
    app.options.lte_scan_band = 20;
    app.applied.sample_rate_hz = (uint32_t)LTE_SAMPLE_RATE_HZ;
}
static void as_nr_scan(void) {
    app.options.run = RUN_NR_SCAN;
    app.options.nr_scan_band = 78;
}

static void as_wifi_scan(void) {
    app.options.run = RUN_WIFI_SCAN;
    app.options.wifi_scan = WIFI_BAND_24;
}

static void as_wifi(void) {
    app.options.run = RUN_WIFI;
    app.options.decode = 1;
    app.options.technology = "wifi";
    app.options.frequency = 2437000000u;
}

static void as_lte_chain(void) {
    app.options.run = RUN_LTE_CHAIN;
    app.options.lte_chain = 1;
    app.options.earfcn = 6200;
    app.options.lte_chain_seconds = 20.0;
}

static void as_lte_chain_band(void) {
    app.options.run = RUN_LTE_CHAIN;
    app.options.lte_chain = 1;
    app.options.lte_chain_band = 20;
}

static void as_calibrate_gsm(void) {
    app.options.run = RUN_CALIBRATE;
    app.options.calibrate = CALIBRATE_GSM;
    app.options.arfcn = 69;
    app.options.calibrate_seconds = 20.0;
}

static void as_calibrate_auto(void) {
    app.options.run = RUN_CALIBRATE;
    app.options.calibrate = CALIBRATE_AUTO;
}

static void as_calibrate_band(void) {
    app.options.run = RUN_CALIBRATE;
    app.options.calibrate = CALIBRATE_LTE;
    app.options.calibrate_band = 20;
}

static void as_calibrate_gps(void) {
    app.options.run = RUN_CALIBRATE;
    app.options.calibrate = CALIBRATE_GPS;
    app.options.calibrate_seconds = 20.0;
    gps_with_a_fix();
}

static void as_survey(void) {
    app.options.run = RUN_SURVEY;
    app.options.survey_report = 1;
    app.options.survey_seen = 1;
    app.options.survey_from_hz = 88000000;
    app.options.survey_to_hz = 108000000;
    app.options.survey_dwell_seconds = 0.1;
}

static void as_decode(void) {
    app.options.decode = 1;
    app.options.technology = "adsb";
}

/* One failure rule: what it had is reported, and it exits 1. */
static void test_a_receiver_that_fails(void) {
    static const struct {
        const char *name;
        void (*as)(void);
        const char *report;
    } runs[] = {
        { "--lte-scan", as_lte_scan, "lte-scan band 20 channels" },
        { "--nr-scan", as_nr_scan, "Scanning 5G band 78" },
        { "--wifi-scan", as_wifi_scan, "wifi-scan band 2.4 channels" },
        { "--technology wifi", as_wifi, "wifi channel 6" },
        { "--lte-chain", as_lte_chain, "held 0 reason no-samples" },
        { "--lte-chain-band", as_lte_chain_band, "reason no-samples" },
        { "--calibrate gsm", as_calibrate_gsm, "reason no-samples" },
        { "--calibrate auto", as_calibrate_auto, "reason no-samples" },
        { "--calibrate-band", as_calibrate_band, "reason no-samples" },
        { "--calibrate gps", as_calibrate_gps, "reason no-samples" },
        { "--survey", as_survey, "survey candidates" },
        { "--decode", as_decode, "Acquisition failed" },
    };
    size_t i;

    for (i = 0; i < sizeof(runs) / sizeof(runs[0]); i++) {
        const char *first;

        plug_in(20);
        runs[i].as();
        check_run(runs[i].name, -1, runs[i].report);
        first = strstr(printed, "stopped sending");
        check_msg(first && !strstr(first + 1, "stopped sending"),
                  "%s: says why, once:\n%s", runs[i].name, printed);
    }
}

/* Where the receiver is goes to neither a report nor the debug log. */
static void test_a_gps_run_says_no_position(void) {
    char path[] = "/tmp/sdrprobe-log-XXXXXX", said[8192];
    int fd = mkstemp(path);
    size_t got;
    FILE *f;

    check_true("somewhere to log", fd >= 0);
    if (fd < 0)
        return;
    close(fd);
    plug_in(20);
    as_calibrate_gps();
    fake_backend_state()->clock.position.known = 1;
    fake_backend_state()->clock.position.latitude = 12.345678;
    fake_backend_state()->clock.position.longitude = 87.654321;
    debug_log_open(path);
    check_run("--calibrate gps", -1, "reason no-samples");
    debug_log_close();
    f = fopen(path, "r");
    got = f ? fread(said, 1, sizeof(said) - 1, f) : 0;
    said[got] = '\0';
    if (f)
        fclose(f);
    remove(path);
    check_true("it logs", got > 0);
    check_true("but not where it is",
               !strstr(said, "12.34") && !strstr(said, "87.65"));
    check_true("nor does it print it",
               !strstr(printed, "12.34") && !strstr(printed, "87.65"));
}

/* A recording is labelled by the view it was asked for with. Three of them
   came out "raw". */
static void test_what_a_recording_is_labelled(void) {
    static const char *const views[] = {
        "fm", "adsb", "gsm", "lte", "nr", "tetra", "srd", "wifi"
    };
    const char *basename, *technology;
    struct options options;
    size_t i;

    memset(&options, 0, sizeof(options));
    for (i = 0; i < sizeof(views) / sizeof(views[0]); i++) {
        check_int(views[i], parse_view(views[i], &options.view), 0);
        cli_record_labels(&options, &basename, &technology);
        check_str("the file", basename, views[i]);
        check_str("and its sidecar", technology, views[i]);
    }
    options.view = SCREEN_SCOPE;
    cli_record_labels(&options, &basename, &technology);
    check_str("the Scope is of no technology", technology, "raw");
    options.technology = "tetra";
    cli_record_labels(&options, &basename, &technology);
    check_str("unless one is named", technology, "tetra");
}

/* Somebody's name and address are in it only when asked for. */
static void test_a_wifi_report_names_nobody(void) {
    struct wifi_air air;
    int names;

    for (names = 0; names < 2; names++) {
        plug_in(20);
        as_wifi();
        app.options.wifi_names = names;
        air = wifi_air_make(6);
        wifi_air_send(&air, wifi_beacon(1, "Planted", 6, 1));
        wifi_air_send(&air, wifi_asking(3, "Elsewhere", 1));
        wifi_air_send(&air, wifi_ack(7));
        wifi_air_quiet(&air, 200000);
        app.wifi.session = air.session;
        check_run("--technology wifi", -1, "network 6 ");
        check_true("no level that is not a number",
                   !strstr(printed, "inf"));
        check_int("a network's name", strstr(printed, "Planted") != NULL,
                  names);
        check_int("one that was asked for",
                  strstr(printed, "Elsewhere") != NULL, names);
        check_int("an address", strstr(printed, "02:00:") != NULL, names);
    }
}

/* And one that will not go where it is sent is no answer either. */
static void test_a_receiver_that_will_not_tune(void) {
    static const struct {
        const char *name;
        void (*as)(void);
        int tuning;
        const char *report;
    } runs[] = {
        { "--lte-scan", as_lte_scan, 2, "lte-scan band 20 channels" },
        { "--wifi-scan", as_wifi_scan, 2, "wifi-scan band 2.4 channels 1 of 13" },
        { "--technology wifi", as_wifi, 1, "Could not tune channel 6" },
        { "--lte-chain", as_lte_chain, 1, "reason no-tune" },
        { "--lte-chain-band", as_lte_chain_band, 2, "reason no-tune" },
        { "--calibrate gsm", as_calibrate_gsm, 1, "reason no-tune" },
        { "--calibrate-band", as_calibrate_band, 2, "reason no-tune" },
        { "--survey", as_survey, 2, "survey candidates" },
    };
    size_t i;

    for (i = 0; i < sizeof(runs) / sizeof(runs[0]); i++) {
        plug_in(1 << 20);
        runs[i].as();
        fake_backend_state()->fail_frequency_in = runs[i].tuning;
        check_run(runs[i].name, -1, runs[i].report);
    }
}

/* Reaching its own end is success, found or not. */
static void test_a_receiver_that_goes_on(void) {
    plug_in(1 << 20);
    as_survey();
    app.options.survey_to_hz = 92000000;
    check_run("--survey", 0, "survey candidates");

    plug_in(1 << 20);
    as_lte_chain();
    app.options.lte_chain_seconds = 0.2;
    check_run("--lte-chain", 0, "lte-chain-summary blocks");

    plug_in(1 << 20);
    as_calibrate_gsm();
    app.options.calibrate_seconds = 0.5;
    check_run("--calibrate gsm", 0, "calibrate-result locked 0");

    plug_in(1 << 20);
    as_decode();
    app.options.duration_seconds = 0.2;
    check_run("--decode", 0, "");
}

static void gsm_scan(void) { enter_gsm(&app, 0.0); start_scan(&app); }
static void gsm_end(void) { gsm_scan_stop(&app); }
static void fm_scan(void) { fm_scan_begin(&app); }
static void fm_end(void) { fm_scan_stop(&app); }

static void lte_scan(void) {
    enter_lte(&app, 0.0);
    scan_start(&app, LTE_SCAN_FOR_OPERATORS, monotonic_seconds());
}
static void lte_end(void) { scan_stop(&app); }

static void nr_scan(void) {
    enter_nr(&app, 0.0);
    nr_scan_begin(&app, nr_view_band(&app));
}
static void nr_end(void) { nr_view_stop(&app); }

static void wifi_scan(void) {
    enter_wifi(&app, 0.0);
    wifi_scan_begin(&app);
}
static void wifi_end(void) { wifi_view_stop(&app); }

static void sweep(void) {
    view_survey_enter(&app, monotonic_seconds());
    survey_start(&app, monotonic_seconds());
}
static void sweep_end(void) { survey_session_stop(&app.survey.session, NULL); }

static void search(void) { startup_begin(&app, 1); }
static void search_end(void) {
    struct startup_session_event event;

    startup_session_skip(&app.startup.session, &event);
}

/* The drift re-check waits for these, and has no list of its own. */
static void test_a_scan_says_it_is_busy(void) {
    static const struct {
        const char *name;
        void (*begin)(void), (*end)(void);
    } walks[] = {
        { "a GSM scan", gsm_scan, gsm_end },
        { "an FM scan", fm_scan, fm_end },
        { "an LTE scan", lte_scan, lte_end },
        { "a 5G scan", nr_scan, nr_end },
        { "a WiFi scan", wifi_scan, wifi_end },
        { "a survey", sweep, sweep_end },
        { "Auto calibration", search, search_end },
    };
    size_t i;

    for (i = 0; i < sizeof(walks) / sizeof(walks[0]); i++) {
        plug_in(1 << 20);
        walks[i].begin();
        check_msg(receiver_busy(&app), "%s: does not say so\n",
                  walks[i].name);
        walks[i].end();
        check_msg(!receiver_busy(&app), "%s: still says so after it\n",
                  walks[i].name);
        unplug();
    }
}

static void stop_button(void) { decode_view_stop_walks(&app); }
static void calibration(void) { open_calibration(&app); }

/* Stop and a calibration end whichever view's walk is running, with no list of
   their own. A walk left under a calibration held its claim, stood still, and
   went on by itself when its view was shown again. */
static void test_any_walk_ends_for_stop_and_for_a_calibration(void) {
    static const struct {
        const char *name;
        void (*begin)(void);
        int view;
    } walks[] = {
        { "GSM", gsm_scan, DECODE_GSM }, { "FM", fm_scan, DECODE_FM },
        { "LTE", lte_scan, DECODE_LTE }, { "5G", nr_scan, DECODE_NR },
        { "WiFi", wifi_scan, DECODE_WIFI },
    };
    static const struct {
        const char *name;
        void (*end)(void);
    } ends[] = {
        { "Stop", stop_button }, { "a calibration", calibration },
    };
    size_t i, j;

    for (i = 0; i < sizeof(walks) / sizeof(walks[0]); i++) {
        for (j = 0; j < sizeof(ends) / sizeof(ends[0]); j++) {
            plug_in(1 << 20);
            app.tab = TAB_DECODE;
            app.decode = (enum decode_kind)walks[i].view;
            walks[i].begin();
            check_msg(receiver_busy(&app), "%s: nothing began\n",
                      walks[i].name);
            ends[j].end();
            check_msg(!receiver_busy(&app), "%s: %s does not end it\n",
                      walks[i].name, ends[j].name);
            unplug();
        }
    }
}

/* What the LTE and 5G views are told that they cannot know of themselves. */
static void test_what_the_cellular_views_are_told(void) {
    struct lte_view_context lte;
    struct nr_view_context nr;

    plug_in(1 << 20);
    app.device.tune_lower_hz = 70e6;
    app.device.tune_upper_hz = 6e9;
    app.lte.earfcn = 3475;
    lte_view_context_from(&app, 12.0, &lte);
    check_int("the band tuned to is band 8", lte.tuned_band, 8);
    check_true("and not the picker's", lte.band_number != 8);
    check_close("no scan, no place in one", (double)lte.scan_candidate_hz, 0.0,
                0.0);
    check_true("what one would cost", lte.scan_channels > 0 &&
                   lte.scan_all_seconds > lte.scan_first_pass_seconds);
    check_true("the bands to pick from", lte.band_count > 0 &&
                                             lte.nr_band_count > 0);
    check_close("the time", lte.now, 12.0, 0.0);
    lte_scan();
    lte_view_context_from(&app, 12.0, &lte);
    check_true("where the scan is", lte.scan_candidate_hz > 700000000);
    unplug();

    plug_in(1 << 20);
    app.device.tune_lower_hz = 70e6;
    app.device.tune_upper_hz = 6e9;
    app.nr.starved = 1;
    nr_view_context_from(&app, &nr);
    check_true("5G has a band", nr.band != NULL && nr.band_count > 0);
    check_int("and a cell that is not being heard", nr.starved, 1);
    check_int("from a receiver", nr.receiver_mode, 1);
    unplug();
}

/* WiFi's blocks last 6.5 ms and take a spectrum every tenth. A calibration
   over it has blocks of 65.5 ms and needs every one of them: it was hearing
   half. */
static void test_a_calibration_over_wifi_hears_every_block(void) {
    struct decode_pace pace;

    plug_in(1 << 20);
    decode_view_pace(&app, &pace);
    check_close("nothing in a hurry", pace.spectrum_every, 0.0, 0.0);
    check_int("nor to be waited for less", pace.wait_ms, 0);
    check_int("a pass is a block", (int)pace.pairs, SAMPLE_BLOCK_PAIRS);

    app.tab = TAB_DECODE;
    app.decode = DECODE_WIFI;
    enter_wifi(&app, 0.0);
    app.wifi.turn_pairs = 3 * SAMPLE_BLOCK_PAIRS;
    decode_view_pace(&app, &pace);
    check_true("WiFi spares the spectrum", pace.spectrum_every > 0.0);
    check_int("and hears several blocks in a pass", (int)pace.pairs,
              3 * SAMPLE_BLOCK_PAIRS);

    /* Nothing measured yet: the blocks are WiFi's own, and as short. */
    open_calibration(&app);
    decode_view_pace(&app, &pace);
    check_true("a calibration just opened still spares it",
               pace.spectrum_every > 0.0);
    check_int("with no turn of WiFi's in the pass", (int)pace.pairs,
              SAMPLE_BLOCK_PAIRS);
    app.applied.sample_rate_hz = 2000000;
    decode_view_pace(&app, &pace);
    check_close("one that measures has them all", pace.spectrum_every, 0.0,
                0.0);
    app.cal.open = 0;
    app.cal.drift_phase = DRIFT_MEASURE;
    decode_view_pace(&app, &pace);
    check_close("and so has the re-check", pace.spectrum_every, 0.0, 0.0);
    app.cal.drift_phase = DRIFT_IDLE;
    unplug();
}

/* On the FM tab, with its scan under way. */
static void fm_is_scanning(void) {
    plug_in(1 << 20);
    gps_with_a_fix();
    app.applied.frequency_hz = 1090000000;
    app.tab = TAB_DECODE;
    app.decode = DECODE_SRD;
    set_decode(&app, DECODE_FM, 0.0);
    check_true("FM: opened outside its band, it scans", receiver_busy(&app));
}

/* A scan moves the receiver, so it ends with the screen it belongs to. */
static void test_an_fm_scan_ends_with_its_screen(void) {
    struct slot_snapshot snapshot;

    fm_is_scanning();
    set_tab(&app, TAB_SCOPE, 0.1);
    check_true("FM: another tab ends it", !receiver_busy(&app));
    check_int("and has the receiver back", app.applied.frequency_hz,
              1090000000);
    set_tab(&app, TAB_DECODE, 0.2);
    check_true("FM: coming back looks again", receiver_busy(&app));
    set_decode(&app, DECODE_TETRA, 0.3);
    check_true("FM: another decode ends it", !receiver_busy(&app));
    unplug();

    fm_is_scanning();
    receiver_clock_poll(&app.clock, &app.source, 1.0);
    check_int("FM: the GPS tab opens over it", open_gps(&app), 0);
    check_true("and the scan goes on", receiver_busy(&app));
    close_overlays(&app);
    fm_scan_stop(&app);
    unplug();

    fm_is_scanning();
    open_calibration(&app);
    check_true("FM: a calibration ends it", !receiver_busy(&app));
    check_int("with the receiver back", app.applied.frequency_hz, 1090000000);
    app.applied.frequency_hz = 936400000;
    memset(&snapshot, 0, sizeof(snapshot));
    frame_advance(&app, &snapshot, 100.0, SDR_DSP_FFT_SIZE);
    check_int("and it is not moved again", app.applied.frequency_hz,
              936400000);
    app.applied.frequency_hz = 1090000000;
    close_overlays(&app);
    check_int("FM: which it remembers", app.fm.scan_cut_short, 1);
    show_decode(&app, DECODE_FM, 101.0);
    check_true("FM: shown again, it looks again", receiver_busy(&app));
    check_int("FM: once", app.fm.scan_cut_short, 0);
    fm_scan_stop(&app);
    check_int("FM: and Stop is not cutting it short", app.fm.scan_cut_short, 0);
    unplug();
}

/* One station, at 104.3 MHz, in whatever the receiver is tuned to. */
static void one_station(void) {
    double rate = app.applied.sample_rate_hz;
    int k;

    for (k = 0; k < SDR_DSP_FFT_SIZE; k++) {
        double hz = app.applied.frequency_hz +
                    ((k + 0.5) / SDR_DSP_FFT_SIZE - 0.5) * rate;

        app.frame.spectrum_average[k] = fabs(hz - 104.3e6) < 50e3 ? -40.0f
                                                                 : -90.0f;
    }
}

/* A block every 30 ms, counted from when the tuner last arrived: that is the
   real clock's, and 2000 blocks by it would be a minute. */
static void scan_it_through(void) {
    double arrived = 0.0, since = 0.0;
    int i;

    for (i = 0; i < 2000 && receiver_busy(&app); i++) {
        if (arrived != app.fm.scan.step_started)
            since = 0.0;
        arrived = app.fm.scan.step_started;
        one_station();
        update_fm_scan(&app, arrived + (since += 0.03), 1);
    }
}

static void test_how_an_fm_scan_leaves_the_receiver(void) {

    fm_is_scanning();
    scan_it_through();
    check_int("FM: it finds the station", app.fm.scan.found_count, 1);
    check_int("FM: and stays on it", app.applied.frequency_hz, 104300000);
    check_true("FM: with no claim left",
               !receiver_lease_token_active(&app.fm.scan_token));
    set_tab(&app, TAB_SCOPE, monotonic_seconds());
    check_int("FM: nor put back on leaving", app.applied.frequency_hz,
              104300000);
    unplug();

    fm_is_scanning();
    fake_backend_state()->fail_frequency_in = 1;
    scan_it_through();
    check_true("FM: a refused step says so",
               strstr(app.fm.scan.status, "would not tune to 89.9 MHz") != NULL);
    check_int("FM: and has the receiver back", app.applied.frequency_hz,
              1090000000);
    check_true("FM: its claim too",
               !receiver_lease_token_active(&app.fm.scan_token));
    unplug();
}

/* What the GSM charts are drawn from goes with the channel it was heard on. */
static void test_back_to_the_scan_drops_the_burst(void) {
    app.gsm.selected_arfcn = 69;
    app.gsm.session.sch_valid = 1;
    gsm_back_to_scan(&app);
    check_int("no channel", app.gsm.selected_arfcn, 0);
    check_int("and no burst of one", app.gsm.session.sch_valid, 0);
}

/* No view has to be remembered here: each is shown, left for another tab and
   left for every other view, and the receiver has to come back each time. */
static void test_every_decode_view_gives_the_receiver_back(void) {
    int kind, other;

    for (kind = 0; kind < DECODE_KIND_COUNT; kind++) {
        for (other = 0; other < DECODE_KIND_COUNT; other++) {
            plug_in(1 << 20);
            app.decode = (enum decode_kind)other;
            set_decode(&app, kind, 0.0);
            check_msg(app.lease.depth == 0,
                      "%d: chosen from the Scope, it takes nothing\n", kind);
            set_tab(&app, TAB_DECODE, 0.0);
            check_msg(app.tab == TAB_DECODE && (int)app.decode == kind,
                      "%d: is up\n", kind);
            set_decode(&app, other, 0.1);
            set_tab(&app, TAB_SCOPE, 0.2);
            check_msg(app.lease.depth == 0 && !receiver_busy(&app),
                      "%d then %d: holds the receiver after it\n", kind,
                      other);
            check_msg(app.applied.frequency_hz == 100000000 &&
                          app.applied.sample_rate_hz == 2000000,
                      "%d then %d: leaves it at %" PRIhertz ", %u\n", kind, other,
                      app.applied.frequency_hz, app.applied.sample_rate_hz);
            unplug();
        }
    }
}

int main(void) {
    test_every_decode_view_gives_the_receiver_back();
    test_back_to_the_scan_drops_the_burst();
    test_any_walk_ends_for_stop_and_for_a_calibration();
    test_a_calibration_over_wifi_hears_every_block();
    test_what_the_cellular_views_are_told();
    test_an_fm_scan_ends_with_its_screen();
    test_how_an_fm_scan_leaves_the_receiver();
    test_a_scan_says_it_is_busy();
    test_a_receiver_that_fails();
    test_what_a_recording_is_labelled();
    test_a_wifi_report_names_nobody();
    test_a_gps_run_says_no_position();
    test_a_receiver_that_will_not_tune();
    test_a_receiver_that_goes_on();
    return check_report("what a scripted run says and exits with, and which scans are busy");
}
