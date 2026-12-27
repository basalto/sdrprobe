/*
 * Where a selected candidate goes next: into its decoder, into the waterfall,
 * into a sweep of its own neighbourhood -- and back from that sweep.
 *
 * All four were branches of `handle_survey_input()`, so a browser had no way
 * to ask for them (`web-visualization/19`). They decide and they move the
 * receiver; none of them draws. The window's buttons and the browser's
 * `survey` commands both end here. Each returns -1 when it did not do what was
 * asked, with the reason in the session's status line.
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "core/band_plan.h"
#include "runtime/app.h"
#include "runtime/runtime.h"
#include "runtime/survey_window.h"
#include "tech/gsm_dsp.h"
#include "tech/lte_dsp.h"

static int refuse(struct survey_session *ss, const char *why) {
    snprintf(ss->status, sizeof(ss->status), "%s", why);
    return -1;
}

/*
 * A candidate to act on and no confirmation pass running, or a refusal.
 *
 * A pass borrows from inside the survey's own claim, so giving
 * that claim up from under it is a return out of order. The window never gets
 * that far -- it waits on a pass -- but a command can arrive at any time.
 */
static int require_candidate(struct survey_view *s) {
    struct survey_session *ss = &s->session;

    if (survey_session_confirming(ss))
        return refuse(ss, "Still asking again; wait for it to finish.");
    if (s->selected < 0 || s->selected >= ss->peak_count)
        return refuse(ss, "Select a candidate first.");
    return 0;
}

/*
 * Leaving the survey needs its claim to be the newest one. A drift re-check
 * borrows on top of it, and leaving from under that would put the old tuning
 * back when the check ends.
 */
static int require_own_receiver(struct app *app) {
    const struct receiver_lease_token *held = &app->survey.lease_token;

    if (receiver_lease_token_active(held) &&
        !receiver_lease_is_top(&app->lease, held))
        return refuse(&app->survey.session,
                      "The receiver is on loan to a calibration check; try "
                      "again when it is done.");
    return 0;
}

/* Where the selected candidate is: measured when it has been, and the sweep's
   own bin until then. */
static double candidate_hz(const struct survey_view *s) {
    const struct survey_session *ss = &s->session;

    return ss->report_valid ? ss->report.centre_hz
                            : survey_bin_hz(s, ss->peaks[s->selected].index);
}

void survey_refresh_fields(struct survey_view *s) {
    uint32_t from_hz;
    uint32_t to_hz;
    double lower;
    double upper;

    if (parse_frequency(s->from, &from_hz) < 0 ||
        parse_frequency(s->to, &to_hz) < 0 || to_hz <= from_hz)
        return;
    lower = (double)from_hz;
    upper = (double)to_hz;
    if (lower == s->field_lower_hz && upper == s->field_upper_hz)
        return;
    s->field_lower_hz = lower;
    s->field_upper_hz = upper;
    /* Typing a range means wanting that range, so the window follows the
       fields. Without this a zoomed window and an edited field would disagree
       about what the one Sweep button is going to sweep. */
    s->view_lower_hz = lower;
    s->view_upper_hz = upper;
    if (s->session.bins > 0)
        survey_clamp_view(s);
}

/*
 * The measurements are the session's to keep; the spelling of the range is
 * the view's, because it is what someone typed.
 */
void survey_keep_current(struct survey_view *s) {
    if (s->session.bins <= 0)
        return;
    survey_session_keep(&s->session);
    snprintf(s->kept_from, sizeof(s->kept_from), "%s", s->from);
    snprintf(s->kept_to, sizeof(s->kept_to), "%s", s->to);
}

int survey_sweep_span(struct app *app, double from, double to, double now) {
    struct survey_view *s = &app->survey;

    survey_format_hz(s->from, sizeof(s->from), (uint32_t)llround(from));
    s->from_length = (int)strlen(s->from);
    survey_format_hz(s->to, sizeof(s->to), (uint32_t)llround(to));
    s->to_length = (int)strlen(s->to);
    return survey_start(app, now);
}

/*
 * A short sweep centred on the candidate, at the dwell now in the field. This
 * is the drill-down the survey is for -- the wide sweep says something is at
 * 943.2 MHz, and a few megahertz swept around it says what its neighbourhood
 * looks like, in bins as fine as the FFT allows rather than the hundreds of
 * kilohertz a full-tuner sweep can afford. `survey_sweep_back()` comes back,
 * because the survey it replaces is kept.
 */
int survey_sweep_around(struct app *app, double now) {
    struct survey_view *s = &app->survey;
    double centre;
    double from;

    if (require_candidate(s) < 0)
        return -1;
    if (survey_session_sweeping(&s->session))
        return refuse(&s->session, "Stop this sweep before starting another.");
    centre = candidate_hz(s);
    from = centre - SURVEY_SCAN_HALF_SPAN_HZ;
    if (from < 1000000.0)
        from = 1000000.0;
    survey_keep_current(s);
    return survey_sweep_span(app, from, centre + SURVEY_SCAN_HALF_SPAN_HZ,
                             now);
}

/*
 * Put the earlier survey back, measurements and all. Restoring only the range
 * fields left the chart still showing the region, which is not what going
 * back means to anyone looking at it.
 */
int survey_sweep_back(struct app *app) {
    struct survey_view *s = &app->survey;
    struct survey_session *ss = &s->session;

    if (survey_session_sweeping(ss) || survey_session_confirming(ss))
        return refuse(ss, "The receiver is busy with this sweep; stop it "
                          "first.");
    if (survey_session_restore(ss) < 0)
        return refuse(ss, "There is no earlier sweep to go back to.");
    snprintf(s->from, sizeof(s->from), "%s", s->kept_from);
    s->from_length = (int)strlen(s->from);
    snprintf(s->to, sizeof(s->to), "%s", s->kept_to);
    s->to_length = (int)strlen(s->to);
    s->selected = -1;
    s->hover = -1;
    s->list_scroll = 0;
    survey_refresh_fields(s);
    survey_reset_view(s);
    snprintf(ss->status, sizeof(ss->status),
             "Back to the sweep of %.3f - %.3f MHz; %d candidates.",
             ss->lower_hz / 1e6, ss->upper_hz / 1e6, ss->peak_count);
    return 0;
}

/*
 * Watch it over time: tune to the candidate and open the waterfall on it. The
 * tuning puts the carrier off centre, as the measurement does, so what appears
 * as a stripe is the signal rather than the receiver's own DC spike sitting in
 * the middle of the span. The history is cleared, because rows drawn at other
 * frequencies say nothing about this one.
 */
int survey_open_waterfall(struct app *app, double now) {
    struct survey_view *s = &app->survey;
    struct survey_session *ss = &s->session;
    double centre;

    if (require_candidate(s) < 0 || require_own_receiver(app) < 0)
        return -1;
    centre = candidate_hz(s);
    survey_session_stop(ss, NULL);
    if (app->receiver_mode &&
        retune_receiver(app, (uint32_t)llround(centre - SURVEY_OFFSET_HZ),
                        app->applied.ppm) < 0) {
        snprintf(ss->status, sizeof(ss->status),
                 "The receiver would not tune to %.4f MHz.", centre / 1e6);
        return -1;
    }
    /*
     * A commit rather than a restore: the operator picked this candidate, so
     * putting back whatever the sweep started from is the opposite of what was
     * just asked for. After the retune succeeded, and before `set_tab()`,
     * whose `view_survey_leave()` would otherwise return the borrowed tuning.
     */
    receiver_commit(app, &s->lease_token);
    app->sv.waterfall_rows = 0;
    /* The tab as well as the view: the survey is a tab of its own and the
       Scope views are behind theirs, so the view alone is one nobody is
       looking at. */
    app->view = VIEW_SPECTRUM;
    set_tab(app, TAB_SCOPE, now);
    return 0;
}

/* The band the LTE view has picked, which entering it parks the receiver in:
   left on another, it would tune straight away from the carrier. */
static void pick_lte_band(struct app *app, int earfcn) {
    const struct lte_band *band = lte_band_for_earfcn((unsigned int)earfcn);
    int bands[LTE_BANDS_MAX];
    int count = view_lte_bands(app, bands);
    int i;

    for (i = 0; band && i < count; i++)
        if (bands[i] == band->band)
            app->lte.scan.band = i;
}

/*
 * Point a decoder at what was found, which is an invitation to go and find
 * out, not a claim about what it is. Only a measured candidate: the sweep's
 * own bin can be hundreds of kilohertz wide.
 */
int survey_inspect(struct app *app, double now) {
    struct survey_view *s = &app->survey;
    struct survey_session *ss = &s->session;
    const struct band_plan_entry *entry;
    double hz;

    if (require_candidate(s) < 0 || require_own_receiver(app) < 0)
        return -1;
    if (!ss->report_valid)
        return refuse(ss, "Not measured yet, so there is nothing to point a "
                          "decoder at.");
    hz = ss->report.centre_hz;
    entry = band_plan_lookup(hz);
    switch (entry ? entry->decoder : BAND_PLAN_NONE) {
    case BAND_PLAN_GSM: {
        int arfcn = gsm_arfcn_for_hz(hz);

        view_survey_leave(app);
        /* Before the tab: enter_gsm() scans the band when no channel has been
           chosen, and the scan would walk off this one and pick its own. */
        if (arfcn > 0)
            app->gsm.selected_arfcn = arfcn;
        set_decode(app, DECODE_GSM, now);
        set_tab(app, TAB_DECODE, now);
        if (arfcn > 0)
            gsm_tune_selected(app, arfcn);
        app->gsm.analysis_mode = 1;
        return 0;
    }
    case BAND_PLAN_ADSB:
        view_survey_leave(app);
        set_decode(app, DECODE_ADSB, now);
        set_tab(app, TAB_DECODE, now);
        if (retune_receiver(app, DEFAULT_FREQUENCY, app->applied.ppm) < 0)
            return refuse(ss, app->receiver_error);
        return 0;
    case BAND_PLAN_LTE: {
        /*
         * Snapped to the channel raster, not tuned to where the energy was. A
         * Zadoff-Chu correlation wants the carrier's centre, and the survey
         * reports the middle of a maximum -- which on a lopsided carrier is
         * not the same place. enter_lte then moves it to 1.92 MS/s, which the
         * cell search refuses to work without (ADR-0014).
         */
        int earfcn = lte_earfcn_for_hz(hz);
        uint32_t centre = 0;
        int tuned = 0;

        view_survey_leave(app);
        set_decode(app, DECODE_LTE, now);
        if (earfcn > 0 &&
            lte_earfcn_downlink_hz((unsigned int)earfcn, &centre)) {
            pick_lte_band(app, earfcn);
            tuned = retune_receiver(app, centre, app->applied.ppm);
        }
        if (tuned < 0)
            refuse(ss, app->receiver_error);
        set_tab(app, TAB_DECODE, now);
        return tuned < 0 ? -1 : 0;
    }
    case BAND_PLAN_FM:
        /*
         * Tuned, and deliberately no band scan.
         *
         * Opening the FM tab normally starts one, which is right when somebody
         * has come to find out what is on air. Arriving from the survey they
         * have already chosen a frequency, and spending twenty-five seconds
         * walking the band before playing it would answer a question they did
         * not ask. enter_fm does not scan when the receiver is already in band
         * II, so tuning before the tab is what keeps it quiet.
         */
        view_survey_leave(app);
        set_decode(app, DECODE_FM, now);
        snprintf(app->fm.frequency, sizeof(app->fm.frequency), "%.1f",
                 hz / 1e6);
        app->fm.frequency_length = (int)strlen(app->fm.frequency);
        fm_tune(app, hz);
        set_tab(app, TAB_DECODE, now);
        return 0;
    case BAND_PLAN_NONE:
        break;
    }
    return refuse(ss, "Nothing here decodes what is allocated at that "
                      "frequency.");
}
