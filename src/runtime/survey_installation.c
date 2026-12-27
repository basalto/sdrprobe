/*
 * Which site and antenna the survey is at, and what follows from a change.
 *
 * Apart from `survey_runtime.c` so its check needs no view, no report and no
 * store: `check-survey-installation` reads the files back off disk.
 */

#include <stdio.h>
#include <string.h>

#include "runtime/app.h"
#include "runtime/config.h"
#include "runtime/installation.h"
#include "runtime/runtime.h"
#include "runtime/site_history.h"
#include "runtime/survey_session.h"

/*
 * Reload what this site has heard, and re-mark this sweep against it.
 *
 * The one place the history reaches a file on this side: the session holds it
 * and marks against it, and only the program knows which installation the
 * baseline belongs to (ADR-0022). Done when the site changes or a sweep ends
 * rather than per frame -- it reads a file, and the answer does not change
 * between frames. It used to be inside the peak finder, which runs on every
 * folded block.
 */
void survey_history_refresh(struct app *app) {
    struct survey_session *ss = &app->survey.session;
    struct site_history history;

    if (!app->config.site[0]) {
        survey_session_set_history(ss, NULL, 0);
        return;
    }
    if (installation_history_load(&app->installation, &history) < 0) {
        survey_session_set_history(ss, NULL, 0);
        return;
    }
    survey_session_set_history(ss, &history, 1);
}

/* The fields start from whatever the last session left. */
void survey_load_installation(struct app *app) {
    struct survey_view *s = &app->survey;
    snprintf(s->site, sizeof(s->site), "%s", app->config.site);
    snprintf(s->antenna, sizeof(s->antenna), "%s", app->config.antenna);
}

/*
 * This receiver's correction at the site just named, if it has one.
 *
 * ADR-0018: a correction belongs to a receiver **and** a site, so only a
 * profile naming both is restored. With none the one in force stays -- it is
 * the same crystal as a moment ago -- and unless that is zero the status line
 * says so, because a reader who has moved would otherwise take it for this
 * site's.
 */
static void restore_correction(struct app *app) {
    struct survey_session *ss = &app->survey.session;
    const char *site = app->installation.site;
    int was = app->applied.ppm;
    int ppm = 0;

    if (!app->receiver_mode || !site[0])
        return;
    if (installation_ppm(&app->installation, &ppm)) {
        if (ppm == app->applied.ppm)
            return;
        /* A drift re-check has the receiver on the calibration's channel, and
           is checking the correction about to be replaced. */
        if (drift_check_end(app) < 0 ||
            retune_receiver(app, app->applied.frequency_hz, ppm) < 0) {
            snprintf(ss->status, sizeof(ss->status),
                     "Site %s: %+d PPM not restored: %.90s", site, ppm,
                     app->receiver_error);
            return;
        }
        app->options.ppm = ppm;
        calibration_correction_moved(app, was);
        snprintf(ss->status, sizeof(ss->status),
                 "Site %s: restored this receiver's %+d PPM.", site, ppm);
    } else if (installation_legacy_ppm(&app->installation, &ppm)) {
        snprintf(ss->status, sizeof(ss->status),
                 "Site %s: its %+d PPM names no receiver, so it is not "
                 "applied; %+d PPM stays.", site, ppm, app->applied.ppm);
    } else if (app->applied.ppm != 0) {
        snprintf(ss->status, sizeof(ss->status),
                 "Site %s: this receiver is not calibrated here; %+d PPM "
                 "stays.", site, app->applied.ppm);
    }
}

/*
 * What is under way was heard through the setup being left, so none of it may
 * reach the new one's history (ADR-0022): a sweep starts again and a
 * confirmation pass, whose claims are about the old history, is given up.
 * Around `restore_correction()`, which both moves the receiver and has the
 * last word on the status line.
 */
static void leave_setup(struct app *app, int moved, double now) {
    struct survey_session *ss = &app->survey.session;
    struct survey_session_event event;

    /* First: a drift re-check borrows on top of the survey, which could then
       give nothing back. */
    drift_check_end(app);
    if (survey_session_confirming(ss)) {
        survey_session_confirm_abandon(ss, &event);
        survey_obey(app, &event, now);
    } else if (survey_session_sweeping(ss)) {
        snprintf(ss->status, sizeof(ss->status),
                 "The setup changed, so the sweep started again.");
        /* A watch at no site has nowhere to write; this says so. */
        if (ss->watching && !app->installation.site[0])
            survey_session_watch(ss, 0, 0, now, &event);
    }
    if (moved)
        restore_correction(app);
    if (survey_session_restart(ss, now, &event) == 0) {
        app->survey.selected = -1;
        survey_obey(app, &event, now);
    }
}

/*
 * And an edit goes straight back to the file.
 *
 * Saved when the field loses focus rather than on every keystroke: a
 * half-typed site is a wrong site, and writing it would leave the wrong one
 * behind if the operator then walked away.
 *
 * The installation moves with the configuration. It is what names the history
 * and the correction (ADR-0018, ADR-0022), and left behind a watch at the new
 * site folded its sweeps into the old one's file (`web-visualization/32`).
 *
 * `config_save()` and not `installation_commit()`, which saves nothing unless
 * a correction changed and would lose the new site.
 */
void survey_commit_installation(struct app *app, double now) {
    struct survey_view *s = &app->survey;
    int moved = strcmp(app->config.site, s->site) != 0;
    int swapped = s->antenna[0] && strcmp(app->config.antenna, s->antenna);
    /* Saying where a sweep is being taken is not going somewhere else. */
    int naming = (!moved || !app->config.site[0]) &&
                 (!swapped || !app->config.antenna[0]);
    int ppm = 0;

    if (!moved && !swapped)
        return;
    if (moved)
        snprintf(app->config.site, sizeof(app->config.site), "%s", s->site);
    if (swapped)
        snprintf(app->config.antenna, sizeof(app->config.antenna), "%s",
                 s->antenna);
    installation_set_id(app->installation.site, app->config.site);
    installation_set_id(app->installation.antenna, app->config.antenna);
    config_remember_site(&app->config, app->config.site);
    config_remember_antenna(&app->config, app->config.antenna);
    config_save(&app->config);
    survey_history_refresh(app);
    /* Unless the correction moves with it, which would leave one half of the
       sweep displaced against the other. */
    if (naming && (!app->receiver_mode ||
                   !installation_ppm(&app->installation, &ppm) ||
                   ppm == app->applied.ppm)) {
        if (moved)
            restore_correction(app);
        return;
    }
    leave_setup(app, moved, now);
}

int claim_correction(struct app *app) {
    char *status = app->cal.status;
    size_t size = sizeof(app->cal.status);
    int ppm = 0;

    /* It moves the correction the readings under way were taken with. */
    if (app->cal.running || app->cal.searching || app->bandscan.running) {
        snprintf(status, size, "Stop the measurement before claiming.");
        return -1;
    }
    if (!installation_identified(&app->installation) ||
        !installation_mentions_legacy(&app->installation, 0, &ppm)) {
        snprintf(status, size,
                 "Nothing to claim, or this receiver has no identity.");
        return -1;
    }
    if (installation_claim_legacy(&app->installation) < 0 ||
        installation_commit(&app->installation, &app->config) < 0) {
        snprintf(status, size, "The configuration could not be written.");
        return -1;
    }
    restore_correction(app);
    snprintf(status, size, "Claimed %+d PPM for this receiver at \"%s\"%s",
             ppm, app->installation.site,
             app->applied.ppm == ppm ? "" : "; it could not be applied yet");
    return 0;
}
