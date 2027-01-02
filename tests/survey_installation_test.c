#define _POSIX_C_SOURCE 200809L

#include "check.h"

#include "runtime/app.h"
#include "runtime/runtime.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/*
 * Naming another site or antenna, and what the program then belongs to.
 *
 * The field used to write the configuration and leave the installation where
 * the program started (`web-visualization/32`), so the history on screen, and
 * the one a watch wrote, were the old setup's. Asserted from the files, in a
 * scratch directory: both the configuration and `surveys/` are the
 * operator's own.
 */

/* Nine megabytes: never a stack local. */
static struct app app;
static int retunes;
static int refuse;
static double clock_now;

double monotonic_seconds(void) { return clock_now; }

int nr_scan_running(const struct app *a) {
    return a->nr.scan.phase != NR_SCAN_IDLE;
}

/* The receiver, as far as this needs one. */
/* How long the tuner takes to move. */
static double a_move_takes;

int retune_receiver(struct app *a, hertz frequency, double ppm) {
    retunes++;
    clock_now += a_move_takes;
    if (refuse) {
        snprintf(a->receiver_error, sizeof(a->receiver_error),
                 "the tuner said no");
        return -1;
    }
    a->applied.frequency_hz = frequency;
    a->applied.ppm = ppm;
    return 0;
}

int retune_receiver_at_rate(struct app *a, hertz frequency, uint32_t rate,
                            double ppm) {
    a->applied.sample_rate_hz = rate;
    return retune_receiver(a, frequency, ppm);
}

int acquisition_recording_status(struct acquisition *acq, uint64_t *bytes,
                                 char *path, size_t size) {
    (void)acq;
    (void)bytes;
    (void)path;
    (void)size;
    return 0;
}

static void set_field(char *field, size_t size, const char *value) {
    snprintf(field, size, "%s", value);
}

static void move_to(const char *site) {
    set_field(app.survey.site, sizeof(app.survey.site), site);
    survey_commit_installation(&app, clock_now);
}

static void listen_on(const char *antenna) {
    set_field(app.survey.antenna, sizeof(app.survey.antenna), antenna);
    survey_commit_installation(&app, clock_now);
}

/* A setup, on its own, for reading and writing its files. */
static struct installation setup_of(const char *site, const char *antenna) {
    struct installation inst;

    installation_reset(&inst);
    installation_identify(&inst, "SN1", "");
    installation_set_id(inst.site, site);
    installation_set_id(inst.antenna, antenna);
    return inst;
}

/* Give a setup a history with one signal in it, heard `sweeps` times. */
static void heard(const char *site, const char *antenna, double hz,
                  int sweeps) {
    struct installation inst = setup_of(site, antenna);
    static struct site_history history;
    float dbfs = -40.0f, prominence = 20.0f;

    site_history_init(&history, site);
    while (sweeps-- > 0)
        site_history_merge(&history, &hz, &dbfs, &prominence, 1, 977.0, 12);
    check_int("a history to find", installation_history_save(&inst, &history),
              0);
}

/* How many sweeps a setup has on file. */
static int sweeps_on_file(const char *site, const char *antenna) {
    struct installation inst = setup_of(site, antenna);
    static struct site_history history;

    return installation_history_load(&inst, &history) == 0 ? history.sweeps
                                                           : 0;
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

/* SN1 at home on a whip, corrected by what it was calibrated to there; it has
   been calibrated on the roof too. */
static void begin(void) {
    forget_the_config();
    memset(&app, 0, sizeof(app));
    retunes = refuse = 0;
    app.receiver_mode = 1;
    app.applied.frequency_hz = 100000000;
    app.applied.ppm = app.options.ppm = 32;
    config_defaults(&app.config);
    set_field(app.config.site, sizeof(app.config.site), "home");
    set_field(app.config.antenna, sizeof(app.config.antenna), "whip");
    config_set_calibration(&app.config, "SN1", "home", 32);
    config_set_calibration(&app.config, "SN1", "roof", 35);
    config_set_calibration(&app.config, "SN2", "field", -7);
    config_set_site_ppm(&app.config, "attic", -36);
    installation_load(&app.installation, &app.config, "SN1", "");
    survey_load_installation(&app);
    heard("home", "whip", 94400000.0, 3);
    heard("roof", "whip", 100300000.0, 5);
    heard("home", "discone", 88000000.0, 2);
    survey_history_refresh(&app);
    check_int("it starts with home's history",
              app.survey.session.history.sweeps, 3);
}

/* What `survey_obey()` does when a watch has folded a sweep in. */
static void a_watched_sweep(void) {
    struct survey_session *ss = &app.survey.session;
    double hz = 101000000.0;
    float dbfs = -40.0f, prominence = 20.0f;

    check_int("there is a history to fold into", ss->history_loaded, 1);
    site_history_merge(&ss->history, &hz, &dbfs, &prominence, 1, 977.0, 12);
    installation_history_save(&app.installation, &ss->history);
}

static void test_the_history_moves_with_the_site(void) {
    begin();
    move_to("roof");
    check_str("the setup is the new one", app.installation.site, "roof");
    check_int("and so is the history", app.survey.session.history.sweeps, 5);
    a_watched_sweep();
    check_int("a watch writes to it", sweeps_on_file("roof", "whip"), 6);
    check_int("and not to the old one", sweeps_on_file("home", "whip"), 3);

    begin();
    move_to("cellar");
    check_int("a place never heard starts empty",
              app.survey.session.history.sweeps, 0);
    unlink("surveys/history-SN1-cellar-whip.txt");
    a_watched_sweep();
    check_int("and fills its own", sweeps_on_file("cellar", "whip"), 1);
    check_int("leaving the old one", sweeps_on_file("home", "whip"), 3);
    unlink("surveys/history-SN1-cellar-whip.txt");

    begin();
    move_to("");
    check_str("nowhere is nowhere", app.installation.site, "");
    check_int("and has no history", app.survey.session.history_loaded, 0);
}

static void test_the_history_moves_with_the_antenna(void) {
    begin();
    listen_on("discone");
    check_str("the setup is the new one", app.installation.antenna,
              "discone");
    check_int("and so is the history", app.survey.session.history.sweeps, 2);
    a_watched_sweep();
    check_int("a watch writes to it", sweeps_on_file("home", "discone"), 3);
    check_int("and not to the old one", sweeps_on_file("home", "whip"), 3);
}

/* ADR-0018: a correction belongs to a receiver and a site. */
static void test_the_correction_is_this_receivers(void) {
    begin();
    move_to("roof");
    check_int("its profile there is restored", app.applied.ppm, 35);
    check_int("for the run", app.options.ppm, 35);
    check_int("without moving the tuning", (int)app.applied.frequency_hz,
              100000000);
    move_to("home");
    check_int("and back", app.applied.ppm, 32);
    check_int("once each way", retunes, 2);

    begin();
    move_to("field");
    check_int("another receiver's is not", app.applied.ppm, 32);
    check_int("and nothing moved", retunes, 0);
    check_true("and it says so",
               strstr(app.survey.session.status, "+32 PPM stays") != NULL);

    begin();
    move_to("attic");
    check_int("nor one that names no receiver", app.applied.ppm, 32);
    check_true("and it says there is one",
               strstr(app.survey.session.status, "-36 PPM") != NULL);
}

/* An antenna is no part of what a correction belongs to, so changing it may
   not put a correction typed for this run back to the one on file. */
static void test_an_antenna_leaves_the_correction(void) {
    begin();
    app.applied.ppm = 5;
    listen_on("discone");
    check_int("a typed correction stands", app.applied.ppm, 5);
    check_int("and nothing moved", retunes, 0);
}

static void test_a_refused_correction_is_said(void) {
    begin();
    refuse = 1;
    move_to("roof");
    check_int("the old correction stands", app.applied.ppm, 32);
    check_int("for the run too", app.options.ppm, 32);
    check_true("and the reason is given",
               strstr(app.survey.session.status, "the tuner said no") !=
                   NULL);
}

static void test_a_capture_is_not_corrected(void) {
    begin();
    app.receiver_mode = 0;
    move_to("roof");
    check_int("nothing to correct", app.applied.ppm, 32);
    check_int("nor to move", retunes, 0);
}

/* What the next start reads, and nothing it was not told to keep. */
static void test_what_reaches_the_file(void) {
    static struct config config;
    double ppm = 0;

    begin();
    /* `--ppm 0` without `--claim-calibration`: in force, and not held. */
    app.applied.ppm = app.options.ppm = 0;
    installation_take_ppm(&app.installation, 0, 0);
    move_to("roof");
    listen_on("discone");
    config_load(&config);
    check_str("the site", config.site, "roof");
    check_str("the antenna", config.antenna, "discone");
    config_calibration_ppm(&config, "SN1", "home", &ppm);
    check_int("and the measured correction is not overwritten", ppm, 32);
}

/* The attic's -36 names no receiver, so moving there left +32 in force. */
static void test_claiming_an_old_correction(void) {
    static struct config config;
    double ppm = 0;

    begin();
    check_int("nothing to claim at home", claim_correction(&app), -1);
    check_int("and nothing moved", app.applied.ppm, 32);

    move_to("attic");
    app.cal.running = 1;
    check_int("not under a measurement", claim_correction(&app), -1);
    app.cal.running = 0;
    check_int("the attic's is claimed", claim_correction(&app), 0);
    check_int("and applied", app.applied.ppm, -36);
    check_int("for the run too", app.options.ppm, -36);
    check_true("and it says so",
               strstr(app.cal.status, "Claimed -36 PPM") != NULL);
    config_load(&config);
    check_int("the file has it",
              config_calibration_ppm(&config, "SN1", "attic", &ppm), 1);
    check_int("under this receiver", ppm, -36);
    check_int("once", claim_correction(&app), -1);

    begin();
    installation_identify(&app.installation, "", "");
    move_to("attic");
    check_int("a receiver with no name cannot", claim_correction(&app), -1);
    check_int("and is not corrected by it", app.applied.ppm, 32);
}

/*
 * The survey under way, on a clock and a spectrum of this check's making: one
 * carrier, 300 kHz above wherever the receiver is.
 */
static float spectrum[SDR_DSP_FFT_SIZE];

static void a_block(void) {
    struct survey_session_event event;
    struct survey_block block;
    int i;

    clock_now += 0.0655;
    for (i = 0; i < SDR_DSP_FFT_SIZE; i++)
        spectrum[i] = -80.0f + (float)(i % 7) * 0.3f;
    spectrum[SDR_DSP_FFT_SIZE / 2 + 307] = -30.0f;
    block = survey_block_of(&app);
    block.spectrum = spectrum;
    survey_session_tick(&app.survey.session, &block, 1, clock_now, &event);
    survey_obey(&app, &event);
}

/* Home on a whip, watching 88-108 MHz and part of the way across it. */
static void begin_watching(void) {
    struct survey_session *ss = &app.survey.session;
    struct survey_session_event event;
    int i;

    begin();
    clock_now = 50.0;
    app.applied.sample_rate_hz = 2000000;
    app.device.full_scale = 127.5f;
    set_field(app.survey.from, sizeof(app.survey.from), "88M");
    set_field(app.survey.to, sizeof(app.survey.to), "108M");
    set_field(app.survey.dwell, sizeof(app.survey.dwell), "0.1");
    app.tab = TAB_SURVEY;
    survey_start(&app, clock_now);
    survey_session_watch(ss, 1, 0, clock_now, &event);
    for (i = 0; i < 200 && ss->step < 5; i++)
        a_block();
    check_int("part of the way across", ss->step, 5);
    check_true("having heard something", ss->peak_count > 0);
}

static void finish_the_sweep(void) {
    struct survey_session *ss = &app.survey.session;
    int before = ss->watch_sweeps, i;

    for (i = 0; i < 400 && ss->watch_sweeps == before; i++)
        a_block();
    check_int("the sweep ends", ss->watch_sweeps, before + 1);
}

static void starts_again(const char *after) {
    struct survey_session *ss = &app.survey.session;

    check_msg(ss->state == SURVEY_SESSION_SWEEPING && ss->step == 0,
              "after %s the sweep carries on from step %d\n", after, ss->step);
    check_msg(ss->peak_count == 0 && ss->blocks_folded == 0,
              "after %s it keeps %d blocks heard before\n", after,
              ss->blocks_folded);
    check_msg(app.applied.frequency_hz ==
                  hertz_of(survey_plan_step_centre(&ss->plan, 0)),
              "after %s the receiver is on %" PRIhertz "\n", after,
              app.applied.frequency_hz);
}

static void test_a_sweep_under_way_starts_again(void) {
    struct survey_session *ss = &app.survey.session;

    begin_watching();
    listen_on("discone");
    starts_again("another antenna");
    check_int("still watching", ss->watching, 1);
    finish_the_sweep();
    check_int("it is filed under the new antenna",
              sweeps_on_file("home", "discone"), 3);
    check_int("and nothing under the old", sweeps_on_file("home", "whip"), 3);

    begin_watching();
    move_to("roof");
    starts_again("another site");
    check_int("with that site's correction", app.applied.ppm, 35);
    check_true("which is still said",
               strstr(ss->status, "+35 PPM") != NULL);

    begin_watching();
    move_to("home");
    check_int("naming the same site changes nothing", ss->step, 5);
}

/* One frame of the serve loop, with nothing new from the receiver. */
static void a_frame(void) {
    clock_now += 0.001;
    if (!app.cal.open && !receiver_lent_to_recheck(&app))
        update_survey(&app, clock_now, 0);
}

/* Calibration pauses a sweep and borrows from it. Another browser can still
   name an antenna. */
static void test_a_change_under_calibration_leaves_it_the_receiver(void) {
    struct survey_session *ss = &app.survey.session;

    begin_watching();
    receiver_borrow_at(&app, &app.survey.lease_token, NULL,
                       app.applied.frequency_hz, 0);
    app.cal.open = 1;
    receiver_borrow_at(&app, &app.cal.lease_token, NULL, 957200000, 0);
    listen_on("discone");
    check_int("the measurement keeps the receiver",
              (int)app.applied.frequency_hz, 957200000);
    check_int("and nothing heard on the whip is kept", ss->peak_count, 0);
    check_int("calibration gives it back",
              receiver_return(&app, &app.cal.lease_token), 0);
    app.cal.open = 0;
    a_frame();
    starts_again("calibration closed");
    a_frame();
    check_int("once", app.survey.restart_due, 0);
}

/* Apply and a claim move the correction without changing the setup. */
static void test_a_correction_moving_starts_it_again(void) {
    struct survey_session *ss = &app.survey.session;
    double started;

    begin_watching();
    a_frame();
    check_int("the same correction carries on", ss->step, 5);
    retune_receiver(&app, app.applied.frequency_hz, 10);
    a_frame();
    starts_again("another correction");
    check_true("and says why", strstr(ss->status, "+10 PPM") != NULL);

    begin_watching();
    survey_session_stop(ss, NULL);
    survey_select(&app, 0, clock_now);
    check_int("one candidate being measured", survey_session_measuring(ss),
              1);
    started = ss->measure_started_at;
    clock_now += 0.5;
    retune_receiver(&app, app.applied.frequency_hz, 10);
    a_frame();
    check_int("is still being measured", survey_session_measuring(ss), 1);
    check_true("from the start", ss->measure_started_at > started + 0.4);
}

/* Sweep, then say where: the site is named, not changed. */
static void test_naming_the_site_keeps_the_sweep(void) {
    struct survey_session *ss = &app.survey.session;

    begin_watching();
    ss->watching = 0;
    app.config.site[0] = app.installation.site[0] = '\0';
    move_to("cellar");
    check_int("the sweep carries on", ss->step, 5);

    /* Unless this receiver is corrected differently there: the first half
       would read displaced against the second. */
    begin_watching();
    ss->watching = 0;
    app.config.site[0] = app.installation.site[0] = '\0';
    move_to("roof");
    starts_again("a site with another correction");
}

static void test_a_pass_under_way_is_given_up(void) {
    struct survey_session *ss = &app.survey.session;
    struct survey_session_event event;
    int i;

    begin_watching();
    ss->watching = 0;
    for (i = 0; i < 400 && survey_session_sweeping(ss); i++)
        a_block();
    check_true("something to ask about",
               survey_session_confirm_changes(ss, clock_now, &event) > 1);
    survey_obey(&app, &event);
    check_int("two claims on the receiver", receiver_lease_depth(&app.lease),
              2);
    listen_on("discone");
    check_int("the pass is over", survey_session_confirming(ss), 0);
    check_int("and gave its claim back", receiver_lease_depth(&app.lease), 1);
    for (i = 0; i < 20; i++)
        a_block();
    check_int("the new antenna's history is its own", ss->history.sweeps, 2);
    check_int("with nothing from the pass in it", ss->history.count, 1);
}

/* A re-check borrows from the screen that is up; the correction it was
   checking is not this site's. */
static void test_moving_during_a_drift_recheck(void) {
    struct receiver_lease_token view = { 0 };

    begin();
    app.cal.auto_drift = 1;
    app.cal.gsm_valid = 1;
    app.cal.gsm_ppm = 32;
    app.cal.gsm_tune_hz = 957200000;
    app.cal.drift_health = CAL_HEALTH_GOOD;
    clock_now = 1000.0;
    receiver_borrow_at(&app, &view, NULL, 1090000000, 0);
    update_drift_check(&app, 0);
    check_int("the re-check has the receiver",
              (int)app.applied.frequency_hz, 957200000);
    move_to("roof");
    check_int("the correction is the roof's", app.applied.ppm, 35);
    check_int("the view has the receiver again",
              (int)app.applied.frequency_hz, 1090000000);
    check_int("and can give it back", receiver_return(&app, &view), 0);
    check_int("to where it was", (int)app.applied.frequency_hz, 100000000);
    check_int("the indicator is not green for home's", app.cal.gsm_valid, 0);
    check_int("but grey", app.cal.drift_health, CAL_HEALTH_UNKNOWN);
}

/* The re-check cannot give the receiver back, so nothing may change under
   it, and it can be asked again. */
static void test_a_recheck_that_will_not_let_go(void) {
    begin();
    app.cal.auto_drift = 1;
    app.cal.gsm_valid = 1;
    app.cal.gsm_ppm = 32;
    app.cal.gsm_tune_hz = 957200000;
    clock_now = 1000.0;
    update_drift_check(&app, 0);
    refuse = 1;
    set_field(app.survey.site, sizeof(app.survey.site), "roof");
    check_int("the change is refused",
              survey_commit_installation(&app, clock_now), -1);
    check_str("the setup is as it was", app.installation.site, "home");
    check_str("and so is the field", app.survey.site, "home");
    check_true("with the reason",
               strstr(app.survey.session.status, "the tuner said no") != NULL);
    refuse = 0;
    move_to("roof");
    check_str("then it goes through", app.installation.site, "roof");
}

/* A due re-check, on a correction it can check. */
static void a_recheck_is_due(void) {
    app.cal.auto_drift = 1;
    app.cal.gsm_valid = 1;
    app.cal.gsm_ppm = 32;
    app.cal.gsm_tune_hz = 957200000;
    app.cal.drift_last_check_at = clock_now - DRIFT_CHECK_INTERVAL_SECONDS;
}

static void it_waits_for(const char *walk) {
    update_drift_check(&app, 0);
    check_msg(app.cal.drift_phase == DRIFT_IDLE &&
                  app.applied.frequency_hz != 957200000,
              "a re-check started during %s\n", walk);
}

static int walking_now;
static int walking(const struct app *a) { (void)a; return walking_now; }

static void test_a_recheck_waits_for_a_walk(void) {
    struct receiver_lease_token walk = { 0 }, still = { 0 };
    struct survey_session *ss = &app.survey.session;
    struct survey_session_event event;
    int i;

    begin();
    clock_now = 1000.0;
    a_recheck_is_due();
    /* Which scans say so is `check-scripted-runs`'s. */
    receiver_borrow(&app, &walk, walking);
    receiver_borrow(&app, &still, NULL);
    walking_now = 1;
    it_waits_for("a walk with another claim on it");
    walking_now = 0;
    update_drift_check(&app, 0);
    check_int("and then starts", (int)app.applied.frequency_hz, 957200000);

    begin();
    clock_now = 1000.0;
    app.applied.sample_rate_hz = 15360000;
    a_recheck_is_due();
    update_drift_check(&app, 0);
    check_int("from a wide rate it measures at GSM's",
              (int)app.applied.sample_rate_hz, GSM_MEASURING_RATE_HZ);
    drift_check_end(&app);
    check_int("and gives the wide one back", (int)app.applied.sample_rate_hz,
              15360000);

    begin_watching();
    ss->watching = 0;
    a_recheck_is_due();
    it_waits_for("a sweep");
    for (i = 0; i < 400 && survey_session_sweeping(ss); i++)
        a_block();
    check_true("something to ask about",
               survey_session_confirm_changes(ss, clock_now, &event) > 0);
    survey_obey(&app, &event);
    it_waits_for("a confirmation pass");
    survey_session_confirm_abandon(ss, &event);
    survey_obey(&app, &event);
    survey_select(&app, 0, clock_now);
    it_waits_for("a measurement");
}

static void test_a_recheck_between_two_sweeps_of_a_watch(void) {
    struct survey_session *ss = &app.survey.session;
    uint32_t first;

    begin_watching();
    a_recheck_is_due();
    it_waits_for("a watch's sweep");
    finish_the_sweep();
    first = hertz_of(survey_plan_step_centre(&ss->plan, 0));
    update_drift_check(&app, 0);
    check_int("it runs between two", (int)app.applied.frequency_hz,
              957200000);
    clock_now += DRIFT_CHECK_SETTLE_SECONDS + 0.1;
    a_frame();
    update_drift_check(&app, 0);
    clock_now += DRIFT_CHECK_MEASURE_SECONDS + 0.1;
    a_frame();
    check_int("the watch waits", ss->step, 0);
    check_int("leaving the receiver alone", (int)app.applied.frequency_hz,
              957200000);
    update_drift_check(&app, 0);
    check_int("it is over", app.cal.drift_phase, DRIFT_IDLE);
    check_int("and the receiver is on the first step",
              (int)app.applied.frequency_hz, (int)first);
    a_frame();
    check_close("whose settle starts now", ss->step_started_at, clock_now,
                1e-9);
    finish_the_sweep();
    check_int("and the watch goes on", ss->watching, 1);
}

/* A retune takes about as long as the settle, and a settle timed from before it
   is over when the tuner arrives. The session says the same of itself: it is
   told when the receiver got there. */
static void test_a_settle_starts_when_the_tuner_is_there(void) {
    struct survey_session *ss = &app.survey.session;
    int step;

    a_move_takes = 0.1;
    begin_watching();
    for (step = ss->step; ss->step == step;)
        a_block();
    check_close("a step of a sweep", ss->step_started_at, clock_now, 1e-9);
    finish_the_sweep();
    a_move_takes = 0.0;
}

int main(void) {
    char scratch[] = "/tmp/sdrprobe-survey-XXXXXX";

    if (!mkdtemp(scratch) || setenv("XDG_CONFIG_HOME", scratch, 1) != 0 ||
        chdir(scratch) != 0) {
        fprintf(stderr, "no scratch directory for the files\n");
        return 1;
    }
    scratch_is_named = 1;
    test_the_history_moves_with_the_site();
    test_the_history_moves_with_the_antenna();
    test_the_correction_is_this_receivers();
    test_an_antenna_leaves_the_correction();
    test_a_refused_correction_is_said();
    test_a_capture_is_not_corrected();
    test_what_reaches_the_file();
    test_claiming_an_old_correction();
    test_a_sweep_under_way_starts_again();
    test_naming_the_site_keeps_the_sweep();
    test_a_pass_under_way_is_given_up();
    test_moving_during_a_drift_recheck();
    test_a_recheck_that_will_not_let_go();
    test_a_change_under_calibration_leaves_it_the_receiver();
    test_a_correction_moving_starts_it_again();
    test_a_recheck_waits_for_a_walk();
    test_a_recheck_between_two_sweeps_of_a_watch();
    test_a_settle_starts_when_the_tuner_is_there();

    forget_the_config();
    unlink("surveys/history-SN1-home-whip.txt");
    unlink("surveys/history-SN1-roof-whip.txt");
    unlink("surveys/history-SN1-home-discone.txt");
    rmdir("surveys");
    rmdir("sdrprobe");
    if (chdir("/") == 0)
        rmdir(scratch);
    return check_report("a change of site or antenna takes the installation "
                        "with it");
}
