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

/* The receiver, as far as this needs one. */
int retune_receiver(struct app *a, uint32_t frequency, int ppm) {
    retunes++;
    if (refuse) {
        snprintf(a->receiver_error, sizeof(a->receiver_error),
                 "the tuner said no");
        return -1;
    }
    a->applied.frequency_hz = frequency;
    a->applied.ppm = ppm;
    return 0;
}

static void set_field(char *field, size_t size, const char *value) {
    snprintf(field, size, "%s", value);
}

static void move_to(const char *site) {
    set_field(app.survey.site, sizeof(app.survey.site), site);
    survey_commit_installation(&app);
}

static void listen_on(const char *antenna) {
    set_field(app.survey.antenna, sizeof(app.survey.antenna), antenna);
    survey_commit_installation(&app);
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

/* SN1 at home on a whip, corrected by what it was calibrated to there; it has
   been calibrated on the roof too. */
static void begin(void) {
    char path[512];

    if (config_path(path, sizeof(path)) == 0)
        unlink(path);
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
    int ppm = 0;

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
    int ppm = 0;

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

int main(void) {
    char scratch[] = "/tmp/sdrprobe-survey-XXXXXX";
    char path[600];

    if (!mkdtemp(scratch) || setenv("XDG_CONFIG_HOME", scratch, 1) != 0 ||
        chdir(scratch) != 0) {
        fprintf(stderr, "no scratch directory for the files\n");
        return 1;
    }
    test_the_history_moves_with_the_site();
    test_the_history_moves_with_the_antenna();
    test_the_correction_is_this_receivers();
    test_an_antenna_leaves_the_correction();
    test_a_refused_correction_is_said();
    test_a_capture_is_not_corrected();
    test_what_reaches_the_file();
    test_claiming_an_old_correction();

    if (config_path(path, sizeof(path)) == 0)
        unlink(path);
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
