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

/* Which site's history the survey was last told to hold. */
static char history_site[64];

void survey_history_refresh(struct app *a) {
    snprintf(history_site, sizeof(history_site), "%s", a->installation.site);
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

/* A receiver with an identity, at a site, uncorrected, with nothing on
   file. */
static void begin(void) {
    char path[512];

    if (config_path(path, sizeof(path)) == 0)
        unlink(path);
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

/* What `update_calibration_measurement()` leaves behind once the gate is
   satisfied. */
static void lock(int source, int channel, int ppm) {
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
    int clear_waterfall = 0;

    return settings_apply(&app, &clear_waterfall);
}

/* What the next start would restore for a receiver and site, or `none`. */
static int on_file(const char *serial, const char *site, int none) {
    static struct config config;
    static struct installation inst;
    int ppm = none;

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

    /* The window's field: rubbing a digit out and putting it back. */
    begin();
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    settings_stage_lock(&app);
    settings_backspace_ppm(&app);
    settings_type_ppm(&app, '2');
    settings_type_ppm(&app, '-');
    settings_type_ppm(&app, 'x');
    check_str("reads the same", app.set.ppm, "32");
    check_int("and applies", apply(), 0);
    check_int("and was typed", on_file("SN1", "home", -999), -999);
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

/*
 * Which site. The survey's field writes the configuration and leaves the
 * installation behind, so a correction measured after a move was filed where
 * the program started.
 */
static void test_it_is_filed_where_it_was_measured(void) {
    begin();
    snprintf(app.config.site, sizeof(app.config.site), "roof");
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    settings_stage_lock(&app);
    check_int("measured after moving", apply(), 0);
    check_int("filed at the new site", on_file("SN1", "roof", -999), 32);
    check_int("and not the old one", on_file("SN1", "home", -999), -999);
    check_str("which stays the site in hand", app.config.site, "roof");
    /* Or the next sweep saves home's history over roof's. */
    check_str("and the survey holds that site's history", history_site,
              "roof");

    begin();
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    settings_stage_lock(&app);
    snprintf(app.config.site, sizeof(app.config.site), "roof");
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
    app.config.site[0] = '\0';
    lock(CALIBRATION_SOURCE_FCCH, 113, 32);
    settings_stage_lock(&app);
    apply();
    check_true("nor one that is nowhere",
               strstr(app.set.notice, "run only: no receiver") != NULL);
}

int main(void) {
    char scratch[] = "/tmp/sdrprobe-settings-XXXXXX";
    char path[600];

    /* The configuration is the operator's own calibration: never theirs. */
    if (!mkdtemp(scratch) || setenv("XDG_CONFIG_HOME", scratch, 1) != 0) {
        fprintf(stderr, "no scratch directory for the configuration\n");
        return 1;
    }
    test_a_staged_lock_is_saved();
    test_staging_alone_disturbs_no_other_setting();
    test_a_typed_number_is_never_saved();
    test_an_unlocked_result_cannot_be_staged();
    test_a_lock_confirming_a_typed_number_is_saved();
    test_an_fcch_lock_turns_the_indicator_green();
    test_an_lte_lock_is_saved_and_not_green();
    test_a_typed_change_ends_a_standing_lock();
    test_a_refusal_files_nothing_and_can_be_retried();
    test_it_is_filed_where_it_was_measured();
    test_nobody_to_file_it_for();

    if (config_path(path, sizeof(path)) == 0)
        unlink(path);
    snprintf(path, sizeof(path), "%s/sdrprobe", scratch);
    rmdir(path);
    rmdir(scratch);
    return check_report("a measured correction is saved and a typed one is "
                        "not");
}
