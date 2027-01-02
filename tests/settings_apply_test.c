#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "fake_backend.h"

#include "runtime/app.h"
#include "runtime/calibration_gate.h"
#include "runtime/runtime.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * Pressing Apply, and what is on file afterwards.
 *
 * The rule is that a *measured* correction is recorded for this receiver and
 * site and a *typed* one is not (`web-visualization/18`). The two can be the
 * same number, so nothing here is asserted from the number: every case reads
 * the configuration back off disk, the way the next start of the program
 * would, because "applied" was always true and "still there tomorrow" was
 * what was missing.
 */

/* Nine megabytes: never a stack local. */
static struct app app;
static double clock_now;

double monotonic_seconds(void) { return clock_now; }

int nr_scan_running(const struct app *a) {
    return a->nr.scan.phase != NR_SCAN_IDLE;
}

static int worker(void *ctx) {
    (void)ctx;
    return 0;
}

struct receiver_runtime runtime_over(struct app *a) {
    struct receiver_runtime rt;

    memset(&rt, 0, sizeof(rt));
    rt.source = &a->source;
    rt.applied = &a->applied;
    rt.error = a->receiver_error;
    rt.error_size = sizeof(a->receiver_error);
    rt.live = a->receiver_mode;
    rt.life.stop = worker;
    rt.life.start = worker;
    return rt;
}

int retune_receiver(struct app *a, hertz frequency, double ppm) {
    struct receiver_runtime rt = runtime_over(a);

    return receiver_runtime_tune(&rt, frequency, ppm);
}

int retune_receiver_at_rate(struct app *a, hertz frequency, uint32_t rate,
                            double ppm) {
    struct receiver_runtime rt = runtime_over(a);

    return receiver_runtime_tune_at_rate(&rt, frequency, rate, ppm);
}

int acquisition_recording_status(struct acquisition *acq, uint64_t *bytes,
                                 char *path, size_t size) {
    (void)acq;
    (void)bytes;
    (void)path;
    (void)size;
    return 0;
}

/* `main()` names a scratch directory for the files. Before it has, the one
   found here is the configuration of whoever runs this. */
static int scratch_is_named;

static void forget_the_config(void) {
    char path[512];

    if (!scratch_is_named) {
        fprintf(stderr, "a test began before the scratch directory\n");
        exit(1);
    }
    if (config_path(path, sizeof(path)) == 0)
        unlink(path);
}

/* A receiver with an identity, at a site, uncorrected, with nothing on
   file. */
static void begin(void) {
    forget_the_config();
    memset(&app, 0, sizeof(app));
    clock_now = 1000.0;
    app.source.backend = fake_backend();
    check_int("the fake opens",
              app.source.backend->open(&app.source, 0, &app.device), 0);
    app.receiver_mode = 1;
    app.applied.frequency_hz = 957200000;
    app.applied.sample_rate_hz = 2000000;
    app.sv.fft_size = SDR_DSP_FFT_SIZE;
    config_defaults(&app.config);
    snprintf(app.config.site, sizeof(app.config.site), "home");
    installation_load(&app.installation, &app.config, "SN1", "");
}

/* What a measurement leaves behind once the gate is
   satisfied. */
static void lock(int source, int channel, double ppm) {
    app.cal.open = 1;
    app.cal.running = 1;
    app.cal.technology = source == CALIBRATION_SOURCE_LTE;
    snprintf(app.cal.channel, sizeof(app.cal.channel), "%d", channel);
    app.cal.expected_hz = 957600000;
    app.cal.tune_hz = 957200000;
    app.cal.suggested_ppm = ppm;
    app.cal.track.source = source;
    app.cal.track.measurements = 80;
    app.cal.track.recent_count = CALIBRATION_RECENT;
    app.cal.track.recent_center = (double)-ppm;
    app.cal.track.stable = 1;
}

static int apply(void) {
    return settings_apply(&app);
}

/* What the next start would restore for a receiver and site, or `none`. */
static int on_file(const char *serial, const char *site, int none) {
    static struct config config;
    static struct installation inst;
    double ppm = none;

    config_load(&config);
    snprintf(config.site, sizeof(config.site), "%s", site);
    installation_load(&inst, &config, serial, "");
    return installation_ppm(&inst, &ppm) ? ppm : none;
}

static void test_a_staged_lock_is_saved(void) {
    begin();
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    check_int("nothing is on file yet", on_file("SN1", "home", -999), -999);

    check_int("a lock can be staged", settings_stage_lock(&app), 0);
    check_int("which applies nothing", app.applied.ppm, 0);
    check_int("nor saves anything", on_file("SN1", "home", -999), -999);

    /* The page is on another tab by now, and arriving there reseeds. */
    open_settings(&app);
    check_str("opening Settings keeps the suggestion", app.set.ppm, "32");

    check_int("and Apply takes it", apply(), 0);
    check_int("the receiver is corrected", app.applied.ppm, 32);
    check_int("and so is the next start", on_file("SN1", "home", -999), 32);
    check_int("but not another receiver's", on_file("SN2", "home", -999),
              -999);
    check_str("the reader is told so", app.set.notice,
              "+32 PPM saved for this receiver and site");

    /* The claim is spent: applying again is not a second measurement. */
    check_int("the lock is used up", app.set.staged_lock.valid, 0);
}

/* Apply commits the whole panel, and staging happens on another screen. */
static void test_staging_alone_disturbs_no_other_setting(void) {
    begin();
    app.sv.fft_size = 4096;
    app.remove_dc = 1;
    app.cal.auto_drift = 1;
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    settings_stage_lock(&app);
    check_int("applied with Settings never opened", apply(), 0);
    check_int("the correction moved", app.applied.ppm, 32);
    check_int("the resolution did not", app.sv.fft_size, 4096);
    check_int("nor DC removal", app.remove_dc, 1);
    check_int("nor the drift check", app.cal.auto_drift, 1);
}

/* Cancel forgets the whole staged set, and the lock with it: left behind, the
   next Apply would save a correction nobody could see. */
static void test_cancel_forgets_what_was_staged(void) {
    begin();
    app.sv.fft_size = 4096;
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    settings_stage_lock(&app);
    app.set.remove_dc = 1;
    app.set.auto_drift = 1;
    app.set.fft_choice = 0;
    settings_cancel(&app);
    check_str("the correction reads as applied", app.set.ppm, "0");
    check_int("no lock is waiting", app.set.staged_lock.valid, 0);
    check_int("nor DC removal", app.set.remove_dc, 0);
    check_int("nor the drift check", app.set.auto_drift, 0);
    check_int("the receiver did not move", app.applied.ppm, 0);
    check_int("applying now changes nothing", apply(), 0);
    check_int("the resolution stands", app.sv.fft_size, 4096);
    check_int("and nothing is saved", on_file("SN1", "home", -999), -999);
}

/*
 * The case matching on the number would get wrong.
 */
static void test_a_typed_number_is_never_saved(void) {
    begin();
    open_settings(&app);
    settings_stage_ppm(&app, 32);
    check_int("a typed correction applies", apply(), 0);
    check_int("to the receiver", app.applied.ppm, 32);
    check_int("and not to the file", on_file("SN1", "home", -999), -999);
    check_str("and says so", app.set.notice,
              "+32 PPM applied for this run only");

    begin();
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    open_settings(&app);
    settings_stage_ppm(&app, 32);
    check_int("equal to the suggestion", apply(), 0);
    check_int("is still typed", on_file("SN1", "home", -999), -999);

    begin();
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    settings_stage_lock(&app);
    open_settings(&app);
    settings_stage_ppm(&app, 32);
    check_int("typed over a staged lock", apply(), 0);
    check_int("replaces it", on_file("SN1", "home", -999), -999);
    check_int("with no health claimed", app.cal.gsm_valid, 0);
}

static void test_an_unlocked_result_cannot_be_staged(void) {
    begin();
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    app.cal.track.stable = 0;
    check_int("not while acquiring", settings_stage_lock(&app), -1);
    open_settings(&app);
    check_str("and the field is untouched", app.set.ppm, "0");
    check_int("so Apply", apply(), 0);
    check_int("changes nothing", app.applied.ppm, 0);
    check_int("and saves nothing", on_file("SN1", "home", -999), -999);
    check_str("nor says it did", app.set.notice, "");

    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    app.cal.open = 0;
    check_int("nor once calibration is left", settings_stage_lock(&app), -1);
}

/* A calibration that confirms the correction in force is still the
   measurement, and the file does not have it. */
static void test_a_lock_confirming_a_typed_number_is_saved(void) {
    begin();
    open_settings(&app);
    settings_stage_ppm(&app, 32);
    apply();
    check_int("typed and not on file", on_file("SN1", "home", -999), -999);

    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    settings_stage_lock(&app);
    check_int("the same number, measured", apply(), 0);
    check_int("is on file", on_file("SN1", "home", -999), 32);
}

static void test_an_fcch_lock_turns_the_indicator_green(void) {
    begin();
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    settings_stage_lock(&app);
    clock_now = 1234.0;
    check_int("an FCCH lock applies", apply(), 0);
    check_int("a GSM reference is valid", app.cal.gsm_valid, 1);
    check_int("on its channel", app.cal.gsm_arfcn, 113);
    check_int("at its correction", app.cal.gsm_ppm, 32);
    check_int("against its carrier", (int)app.cal.gsm_expected_hz, 957600000);
    check_int("from its tuning", (int)app.cal.gsm_tune_hz, 957200000);
    check_int("the indicator is green", app.cal.drift_health,
              CAL_HEALTH_GOOD);
    check_int("the re-check is idle", app.cal.drift_phase, DRIFT_IDLE);
    check_close("and due an interval from now", app.cal.drift_last_check_at,
                1234.0, 1e-9);
    check_int("the residuals start over", app.cal.track.recent_count, 0);
    check_int("so the old lock does not stand", app.cal.track.stable, 0);
    check_int("still measuring the same source", app.cal.track.source,
              CALIBRATION_SOURCE_FCCH);

    /* Another setting applied afterwards leaves that alone. */
    app.set.remove_dc = 1;
    check_int("a later Apply", apply(), 0);
    check_int("keeps the reference", app.cal.gsm_valid, 1);
    check_str("and claims nothing about the PPM", app.set.notice, "");

    settings_stage_ppm(&app, 5);
    check_int("a typed change", apply(), 0);
    check_int("drops it", app.cal.gsm_valid, 0);
    check_int("to grey", app.cal.drift_health, CAL_HEALTH_UNKNOWN);
    check_int("and the measurement stays on file",
              on_file("SN1", "home", -999), 32);
}

static void test_hundredths_are_kept(void) {
    static struct config config;
    double ppm = 0.0;

    begin();
    lock(CALIBRATION_SOURCE_GPS, 0, 0);
    app.cal.suggested_ppm = -3.64;
    settings_stage_lock(&app);
    check_str("the field shows them", app.set.ppm, "-3.64");
    check_int("they apply", apply(), 0);
    check_true("to the receiver", fake_backend_state()->ppm == -3.64);
    check_true("and it says them",
               strstr(app.set.notice, "-3.64 PPM saved") != NULL);
    config_load(&config);
    config_calibration_ppm(&config, "SN1", "home", &ppm);
    check_true("and they are on file", ppm == -3.64);
    check_int("applying again", apply(), 0);
    check_int("changes nothing", app.cal.gps_valid, 1);
}

static void test_a_gps_lock_is_saved(void) {
    begin();
    lock(CALIBRATION_SOURCE_GPS, 0, -4);
    settings_stage_lock(&app);
    check_int("a GPS lock applies", apply(), 0);
    check_int("and is on file", on_file("SN1", "home", -999), -4);
    check_int("its reference is valid", app.cal.gps_valid, 1);
    check_int("at its correction", app.cal.gps_ppm, -4);
    check_int("and no cell claims it", app.cal.lte_valid || app.cal.gsm_valid,
              0);

    /* The same number typed later is not that measurement (ADR-0006). */
    settings_stage_ppm(&app, 10);
    apply();
    settings_stage_ppm(&app, -4);
    check_int("typed back", apply(), 0);
    check_int("nothing measured it", app.cal.gps_valid, 0);

    /* Nor when another reference was applied in between. */
    begin();
    lock(CALIBRATION_SOURCE_LTE, 6300, -3);
    settings_stage_lock(&app);
    apply();
    lock(CALIBRATION_SOURCE_GPS, 0, -4);
    settings_stage_lock(&app);
    apply();
    check_int("the cell stands beside the pulse", app.cal.lte_valid, 1);
    settings_stage_ppm(&app, -3);
    check_int("typing the cell's number", apply(), 0);
    check_int("is not the cell measuring it", app.cal.lte_valid, 0);
}

static void test_an_lte_lock_is_saved_and_not_green(void) {
    begin();
    lock(CALIBRATION_SOURCE_LTE, 6200, 33);
    settings_stage_lock(&app);
    check_int("an LTE lock applies", apply(), 0);
    check_int("and is on file", on_file("SN1", "home", -999), 33);
    check_int("its reference is valid", app.cal.lte_valid, 1);
    check_int("at its correction", app.cal.lte_ppm, 33);
    check_int("on its channel", app.cal.lte_earfcn, 6200);
    check_int("but no tone backs it", app.cal.gsm_valid, 0);
    check_int("so nothing turned green", app.cal.drift_health,
              CAL_HEALTH_UNKNOWN);
}

/* Residuals measured against one correction and read against another give a
   suggestion belonging to neither, which a standing lock could then file. */
static void test_a_typed_change_ends_a_standing_lock(void) {
    begin();
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    open_settings(&app);
    settings_stage_ppm(&app, 10);
    apply();
    check_int("the lock no longer stands", settings_stage_lock(&app), -1);
}

static void test_a_refusal_files_nothing_and_can_be_retried(void) {
    begin();
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    app.cal.gsm_valid = 1;
    settings_stage_lock(&app);
    open_settings(&app);
    fake_backend_state()->fail_frequency_in = 1;
    check_int("the receiver refuses", apply(), -1);
    check_true("and says why", app.set.error[0] != '\0');
    check_int("nothing is on file", on_file("SN1", "home", -999), -999);
    check_int("an earlier reference still stands", app.cal.gsm_valid, 1);
    check_int("trying again", apply(), 0);
    check_int("files it", on_file("SN1", "home", -999), 32);
}

/* What naming another site does; `check-survey-installation` has the rest. */
static void move_to(const char *site) {
    snprintf(app.config.site, sizeof(app.config.site), "%s", site);
    installation_set_id(app.installation.site, site);
}

static void test_it_is_filed_where_it_was_measured(void) {
    begin();
    move_to("roof");
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    settings_stage_lock(&app);
    check_int("measured after moving", apply(), 0);
    check_int("filed at the new site", on_file("SN1", "roof", -999), 32);
    check_int("and not the old one", on_file("SN1", "home", -999), -999);
    check_str("which stays the site in hand", app.config.site, "roof");

    begin();
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    settings_stage_lock(&app);
    move_to("roof");
    check_int("moved after measuring", apply(), 0);
    check_int("applies", app.applied.ppm, 32);
    check_int("and is filed at neither", on_file("SN1", "roof", -999), -999);
    check_int("site", on_file("SN1", "home", -999), -999);
    check_true("and says it was the site",
               strstr(app.set.notice, "run only: the site changed") != NULL);
}

static void test_nobody_to_file_it_for(void) {
    begin();
    installation_load(&app.installation, &app.config, "", "");
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    settings_stage_lock(&app);
    check_int("an unidentified receiver", apply(), 0);
    check_int("is still corrected", app.applied.ppm, 32);
    check_true("and told it was not saved",
               strstr(app.set.notice, "run only: no receiver") != NULL);

    begin();
    move_to("");
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    settings_stage_lock(&app);
    apply();
    check_true("nor one that is nowhere",
               strstr(app.set.notice, "run only: no receiver") != NULL);
}

/*
 * A decode view holding the receiver at 1090 MHz, and a re-check that has
 * borrowed it from under that view to look at the calibration's channel.
 */
static struct receiver_lease_token view;

static void begin_mid_recheck(void) {
    begin();
    memset(&view, 0, sizeof(view));
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    settings_stage_lock(&app);
    apply();
    app.cal.open = app.cal.running = 0;
    app.set.open = 0;
    app.cal.auto_drift = 1;
    retune_receiver(&app, 100000000, 32);
    receiver_borrow_at(&app, &view, NULL, 1090000000, 0);
    clock_now += DRIFT_CHECK_INTERVAL_SECONDS + 1.0;
    update_drift_check(&app, 0);
    check_int("the re-check has the receiver",
              (int)app.applied.frequency_hz, 957200000);
    check_int("and says so", app.cal.drift_health, CAL_HEALTH_CHECKING);
}

/* Whatever ended the re-check, the view under it has the receiver again and
   can give it back in its turn. */
static void the_view_has_it_back(const char *after) {
    check_msg(app.applied.frequency_hz == 1090000000,
              "after %s the receiver is on %" PRIhertz
              ", not the view's 1090 MHz\n", after,
              app.applied.frequency_hz);
    check_msg(app.cal.drift_phase == DRIFT_IDLE &&
                  app.cal.drift_health != CAL_HEALTH_CHECKING,
              "after %s the re-check is still under way\n", after);
    check_msg(receiver_return(&app, &view) == 0 &&
                  app.applied.frequency_hz == 100000000 &&
                  receiver_lease_depth(&app.lease) == 0,
              "after %s the view could not give the receiver back\n", after);
}

static void test_applying_during_a_recheck_gives_the_receiver_back(void) {
    begin_mid_recheck();
    open_settings(&app);
    settings_stage_ppm(&app, 10);
    check_int("a typed correction applies", apply(), 0);
    check_int("to the receiver", app.applied.ppm, 10);
    check_int("and is not verified", app.cal.drift_health,
              CAL_HEALTH_UNKNOWN);
    the_view_has_it_back("a typed correction");

    begin_mid_recheck();
    app.set.staged_lock.valid = 1;
    app.set.staged_lock.source = CALIBRATION_SOURCE_FCCH;
    app.set.staged_lock.ppm = 33;
    app.set.staged_lock.tune_hz = 957200000;
    open_settings(&app);
    check_int("a measured one applies", apply(), 0);
    check_int("to the receiver too", app.applied.ppm, 33);
    check_int("and is", app.cal.drift_health, CAL_HEALTH_GOOD);
    the_view_has_it_back("a measured correction");

    /* The box that turns the check off is on the same panel. */
    begin_mid_recheck();
    open_settings(&app);
    app.set.auto_drift = 0;
    check_int("turning the re-check off applies", apply(), 0);
    check_int("and the correction is as good as it was",
              app.cal.drift_health, CAL_HEALTH_GOOD);
    the_view_has_it_back("turning it off");
}

/* A re-check that runs its course ends the same way as one given up, and a
   receiver that will not go back leaves it holding the claim. */
static void test_a_recheck_that_ends_by_itself(void) {
    double checked;

    begin_mid_recheck();
    checked = app.cal.drift_checked_at;
    clock_now += DRIFT_CHECK_SETTLE_SECONDS + 0.1;
    update_drift_check(&app, 0);
    clock_now += DRIFT_CHECK_MEASURE_SECONDS + 0.1;
    fake_backend_state()->fail_frequency_in = 1;
    update_drift_check(&app, 0);
    check_true("the claim is not forgotten",
               app.cal.drift_phase != DRIFT_IDLE);
    clock_now += DRIFT_CHECK_MEASURE_SECONDS + 0.1;
    update_drift_check(&app, 0);
    check_close("no tone was found, so nothing was checked",
                app.cal.drift_checked_at, checked, 1e-9);
    the_view_has_it_back("a refused return");

    /* Nor is it forgotten when the box that turns the check off is what ended
       it: no view is fed until the receiver is back. */
    begin_mid_recheck();
    open_settings(&app);
    app.set.auto_drift = 0;
    fake_backend_state()->fail_frequency_in = 1;
    check_int("the receiver will not go back", apply(), -1);
    app.set.open = 0;
    update_drift_check(&app, 0);
    check_true("it is not asked again at once",
               app.cal.drift_phase != DRIFT_IDLE);
    clock_now += DRIFT_CHECK_MEASURE_SECONDS + 0.1;
    update_drift_check(&app, 0);
    the_view_has_it_back("a refused return with the check off");
}

/* A look at the clock every five seconds, from a crystal 3.625 ppm slow. */
static void five_seconds(int times, long long second_ns) {
    while (times--) {
        clock_now += RECEIVER_CLOCK_INTERVAL_SECONDS;
        fake_backend_state()->clock.pulse_at += 5 * second_ns;
        check_int("the clock is looked at",
                  receiver_clock_poll(&app.clock, &app.source, clock_now), 1);
        update_pulse_drift(&app, clock_now);
    }
}

static void begin_with_a_gps(void) {
    struct device_clock *c;

    begin();
    fake_backend_state()->has_clock = 1;
    c = &fake_backend_state()->clock;
    c->has_gps = c->gps_answered = c->gps_fix = c->has_pulse = 1;
    c->pulse_at = 1000000000LL;
}

static void test_a_pulse_checks_the_correction(void) {
    uint32_t tuned;

    begin_with_a_gps();
    five_seconds(20, 999996375LL);
    check_int("no correction has not drifted", app.cal.drift_health,
              CAL_HEALTH_UNKNOWN);

    lock(CALIBRATION_SOURCE_GPS, 0, -4);
    settings_stage_lock(&app);
    apply();
    tuned = app.applied.frequency_hz;
    check_int("not checked yet", app.cal.drift_health, CAL_HEALTH_UNKNOWN);
    five_seconds(1, 999996375LL);
    check_int("the next look checks it", app.cal.drift_health,
              CAL_HEALTH_GOOD);
    check_close("against what it leaves", app.cal.drift_ppm, -0.375, 1e-3);
    check_close("just now", app.cal.drift_checked_at, clock_now, 0.0);

    /* The crystal warms by three parts in a million. */
    five_seconds(3, 999999375LL);
    check_int("a few readings are not a drift", app.cal.drift_health,
              CAL_HEALTH_GOOD);
    five_seconds(9, 999999375LL);
    check_int("a minute of them is", app.cal.drift_health, CAL_HEALTH_DRIFT);
    check_close("by that much", app.cal.drift_ppm, -3.375, 1e-3);
    check_true("and says so", app.cal.drift_notice[0] != '\0');
    check_int("nothing was retuned", (int)app.applied.frequency_hz,
              (int)tuned);

    settings_stage_ppm(&app, -1);
    apply();
    check_int("another correction is not yet checked", app.cal.drift_health,
              CAL_HEALTH_UNKNOWN);
    five_seconds(1, 999999375LL);
    check_int("then it is, though it was typed", app.cal.drift_health,
              CAL_HEALTH_GOOD);
    check_str("with the notice gone", app.cal.drift_notice, "");
}

static void test_a_pulse_spares_the_gsm_recheck(void) {
    begin_with_a_gps();
    lock(CALIBRATION_SOURCE_FCCH, 113, -4);
    settings_stage_lock(&app);
    apply();
    app.cal.open = app.cal.running = app.set.open = 0;
    app.cal.auto_drift = 1;
    five_seconds(70, 999996375LL);
    update_drift_check(&app, 0);
    check_int("while the pulse checks it", app.cal.drift_phase, DRIFT_IDLE);

    /* The view is lost: the pulse's verdict stands, and GSM's turn comes. */
    fake_backend_state()->clock.gps_fix = 0;
    five_seconds(1, 999996375LL);
    check_int("readings from before are not kept", app.clock.crystal_count, 0);
    clock_now += DRIFT_CHECK_INTERVAL_SECONDS + 1.0;
    update_drift_check(&app, 0);
    check_int("and without it GSM does", app.cal.drift_phase, DRIFT_SETTLE);
}

int main(void) {
    char scratch[] = "/tmp/sdrprobe-settings-XXXXXX";
    char path[600];

    /* The configuration is the operator's own calibration: never theirs. */
    if (!mkdtemp(scratch) || setenv("XDG_CONFIG_HOME", scratch, 1) != 0) {
        fprintf(stderr, "no scratch directory for the configuration\n");
        return 1;
    }
    scratch_is_named = 1;
    test_a_staged_lock_is_saved();
    test_staging_alone_disturbs_no_other_setting();
    test_cancel_forgets_what_was_staged();
    test_a_typed_number_is_never_saved();
    test_an_unlocked_result_cannot_be_staged();
    test_a_lock_confirming_a_typed_number_is_saved();
    test_an_fcch_lock_turns_the_indicator_green();
    test_a_gps_lock_is_saved();
    test_hundredths_are_kept();
    test_an_lte_lock_is_saved_and_not_green();
    test_a_typed_change_ends_a_standing_lock();
    test_a_refusal_files_nothing_and_can_be_retried();
    test_it_is_filed_where_it_was_measured();
    test_nobody_to_file_it_for();
    test_applying_during_a_recheck_gives_the_receiver_back();
    test_a_recheck_that_ends_by_itself();
    test_a_pulse_checks_the_correction();
    test_a_pulse_spares_the_gsm_recheck();

    forget_the_config();
    snprintf(path, sizeof(path), "%s/sdrprobe", scratch);
    rmdir(path);
    rmdir(scratch);
    return check_report("a measured correction is saved and a typed one is "
                        "not");
}
