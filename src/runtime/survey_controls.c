/*
 * The survey's controls, as a Viewer asks for them: who may, and when.
 *
 * What each does is the session's and the survey runtime's. These are asked by
 * name, over a link, by a page that may be showing something else, and have to
 * say why when they do not act.
 */

#include <stdio.h>

#include "runtime/app.h"
#include "runtime/runtime.h"

/* The survey has borrowed the receiver only while it is the screen that is up,
   and nothing steps a sweep or a pass from any other. */
static int survey_is_up(const struct app *app, char *error, size_t cap) {
    if (app->tab == TAB_SURVEY && !app->cal.open && !app->set.open)
        return 1;
    snprintf(error, cap, "the Survey is not the screen that is up");
    return 0;
}

/* And for what would put it on something else: a pass that is asking again has
   the receiver, and the next retune would undo it or strand what it borrowed. */
static int survey_is_free(const struct app *app, char *error, size_t cap) {
    if (!survey_is_up(app, error, cap))
        return 0;
    if (!survey_session_confirming(&app->survey.session))
        return 1;
    snprintf(error, cap, "still asking again; wait for it to finish");
    return 0;
}

/* The session's own words for it. */
static int said(const struct app *app, int done, char *error, size_t cap) {
    if (done >= 0)
        return 0;
    snprintf(error, cap, "%s", app->survey.session.status);
    return -1;
}

int survey_control_sweep(struct app *app, const char *from, const char *to,
                         const char *dwell, double now, char *error,
                         size_t cap) {
    struct survey_view *s = &app->survey;

    if (!survey_is_free(app, error, cap))
        return -1;
    snprintf(s->from, sizeof(s->from), "%s", from);
    snprintf(s->to, sizeof(s->to), "%s", to);
    snprintf(s->dwell, sizeof(s->dwell), "%s", dwell);
    return said(app, survey_start(app, now), error, cap);
}

int survey_control_select(struct app *app, int index, double now, char *error,
                          size_t cap) {
    if (!survey_is_free(app, error, cap))
        return -1;
    survey_select(app, index, now);
    return 0;
}

int survey_control_ask(struct app *app, double now, char *error, size_t cap) {
    struct survey_session *ss = &app->survey.session;
    struct survey_session_event event;
    const char *nothing;

    if (!survey_is_up(app, error, cap))
        return -1;
    if (survey_session_confirming(ss) || survey_session_sweeping(ss))
        return 0;
    nothing = survey_session_nothing_to_ask(ss);
    if (nothing)
        snprintf(ss->status, sizeof(ss->status), "%s", nothing);
    else if (!app->receiver_mode)
        snprintf(ss->status, sizeof(ss->status),
                 "Asking again needs a live receiver.");
    else if (survey_session_confirm_changes(ss, now, &event) > 0)
        survey_obey(app, &event);
    return 0;
}

int survey_control_watch(struct app *app, double now, char *error,
                         size_t cap) {
    struct survey_session_event event;

    if (!survey_is_free(app, error, cap))
        return -1;
    if (survey_session_watch(&app->survey.session,
                             app->config.site[0] != '\0', 0, now, &event) < 0)
        return said(app, -1, error, cap);
    survey_obey(app, &event);
    return 0;
}

int survey_control_stop(struct app *app, enum survey_control_what what,
                        char *error, size_t cap) {
    struct survey_session *ss = &app->survey.session;
    struct survey_session_event event;

    if (what == SURVEY_CONTROL_WATCH) {
        survey_session_watch_stop(ss);
        return 0;
    }
    if (what == SURVEY_CONTROL_ASK ? !survey_session_confirming(ss)
                                   : !survey_session_sweeping(ss))
        return 0;
    /* Calibration borrowed from it, so what it has cannot go back yet. */
    if (app->cal.open) {
        snprintf(error, cap, "the calibration has the receiver; close it "
                             "first");
        return -1;
    }
    if (what == SURVEY_CONTROL_ASK)
        survey_session_confirm_abandon(ss, &event);
    else
        survey_session_stop(ss, &event);
    survey_obey(app, &event);
    return 0;
}

int survey_control_around(struct app *app, const char *dwell, double now,
                          char *error, size_t cap) {
    if (!survey_is_up(app, error, cap))
        return -1;
    if (dwell[0])
        snprintf(app->survey.dwell, sizeof(app->survey.dwell), "%s", dwell);
    return said(app, survey_sweep_around(app, now), error, cap);
}

int survey_control_zoom(struct app *app, const char *from, const char *to,
                        const char *dwell, double now, char *error,
                        size_t cap) {
    if (!survey_is_up(app, error, cap))
        return -1;
    return said(app, survey_sweep_zoom(app, from, to, dwell, now), error, cap);
}

int survey_control_back(struct app *app, char *error, size_t cap) {
    if (!survey_is_up(app, error, cap))
        return -1;
    return said(app, survey_sweep_back(app), error, cap);
}

int survey_control_waterfall(struct app *app, double now, char *error,
                             size_t cap) {
    if (!survey_is_up(app, error, cap))
        return -1;
    return said(app, survey_open_waterfall(app, now), error, cap);
}

int survey_control_inspect(struct app *app, double now, char *error,
                           size_t cap) {
    if (!survey_is_up(app, error, cap))
        return -1;
    return said(app, survey_inspect(app, now), error, cap);
}

/* These three describe where the receiver is and not what it is doing, so any
   screen may ask. A site typed and not yet committed is saved with the sweep. */
int survey_control_save(struct app *app, double now, char *error, size_t cap) {
    if (said(app, survey_commit_installation(app, now), error, cap) < 0)
        return -1;
    survey_save_sweep(app);
    return 0;
}

int survey_control_site(struct app *app, const char *site, double now,
                        char *error, size_t cap) {
    snprintf(app->survey.site, sizeof(app->survey.site), "%s", site);
    return said(app, survey_commit_installation(app, now), error, cap);
}

int survey_control_antenna(struct app *app, const char *antenna, double now,
                           char *error, size_t cap) {
    snprintf(app->survey.antenna, sizeof(app->survey.antenna), "%s", antenna);
    return said(app, survey_commit_installation(app, now), error, cap);
}
