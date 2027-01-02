#define _POSIX_C_SOURCE 200809L

#include "check.h"

#include "core/survey_bands.h"
#include "runtime/app.h"
#include "runtime/runtime.h"

#include <string.h>

/*
 * Where a selected candidate goes next, and where that leaves the receiver.
 *
 * The survey's own runtime and the real lease; the receiver, the tabs and the
 * decoders are stood in for and write down what was asked of them, in order,
 * because the order is half of what is being decided.
 */

/* Nine megabytes: never a stack local. */
static struct app app;
static char asked[512];
static int refuse;

static void note(const char *what, double value) {
    size_t at = strlen(asked);

    snprintf(asked + at, sizeof(asked) - at, "%s%s %.0f", at ? ", " : "",
             what, value);
}

double monotonic_seconds(void) { return 0.0; }

/* The receiver, as far as this needs one. */
int retune_receiver(struct app *a, hertz frequency, double ppm) {
    (void)ppm;
    note("tune", (double)frequency);
    if (refuse)
        return -1;
    a->applied.frequency_hz = frequency;
    return 0;
}

int retune_receiver_at_rate(struct app *a, hertz frequency, uint32_t rate,
                            double ppm) {
    a->applied.sample_rate_hz = rate;
    return retune_receiver(a, frequency, ppm);
}

int drift_check_end(struct app *a) {
    (void)a;
    return 0;
}

void calibration_correction_moved(struct app *a, double was) {
    (void)a;
    (void)was;
}

void set_tab(struct app *a, int tab, double now) {
    (void)now;
    if (a->tab == TAB_SURVEY)
        view_survey_leave(a);
    a->tab = tab;
    note("tab", tab);
    /* What enter_gsm() does with no channel chosen. */
    if (tab == TAB_DECODE && a->decode == DECODE_GSM &&
        a->cal.gsm_arfcn <= 0 && a->gsm.selected_arfcn <= 0)
        note("scan", 0.0);
}

void set_decode(struct app *a, int kind, double now) {
    (void)now;
    a->decode = kind;
    note("decode", kind);
}

void gsm_tune_selected(struct app *a, int arfcn) {
    (void)a;
    note("arfcn", arfcn);
}

int fm_tune(struct app *a, double hz) {
    (void)a;
    note("fm", hz);
    return 0;
}

/* A finished sweep of 88-108 MHz with one candidate selected, on a receiver
   that was at 100 MHz before the survey borrowed it. */
static void begin(void) {
    struct survey_view *s = &app.survey;
    struct survey_session *ss = &s->session;

    memset(&app, 0, sizeof(app));
    refuse = 0;
    app.receiver_mode = 1;
    app.applied.frequency_hz = 100000000;
    app.applied.sample_rate_hz = 2000000;
    app.device.tune_lower_hz = 24000000.0;
    app.device.tune_upper_hz = 1766000000.0;
    app.tab = TAB_SURVEY;
    view_survey_defaults(&app);
    snprintf(s->from, sizeof(s->from), "88M");
    snprintf(s->to, sizeof(s->to), "108M");
    survey_start(&app, 1.0);
    survey_session_stop(ss, NULL);
    ss->peak_count = 1;
    ss->peaks[0].index = ss->bins / 2;
    s->selected = 0;
    asked[0] = '\0';
}

static void measured_at(double hz) {
    app.survey.session.report_valid = 1;
    app.survey.session.report.centre_hz = hz;
}

static void test_a_sweep_around_and_back(void) {
    struct survey_view *s = &app.survey;
    struct survey_session *ss = &s->session;

    begin();
    measured_at(94400000.0);
    check_int("a sweep around it starts", survey_sweep_around(&app, 2.0), 0);
    check_int("and is a sweep", survey_session_sweeping(ss), 1);
    check_str("from two megahertz below", s->from, "92400K");
    check_str("to two above", s->to, "96400K");
    check_int("not a second one on top", survey_sweep_around(&app, 2.0), -1);
    check_int("no going back while it walks", survey_sweep_back(&app), -1);
    check_int("which leaves it walking", survey_session_sweeping(ss), 1);

    survey_session_stop(ss, NULL);
    check_int("then back", survey_sweep_back(&app), 0);
    check_str("the range as it was typed", s->from, "88M");
    check_str("both ends", s->to, "108M");
    check_close("the sweep itself", ss->lower_hz, 88000000.0, 1.0);
    check_int("with its candidates", ss->peak_count, 1);
    check_int("none of them selected", s->selected, -1);
    check_int("once", survey_sweep_back(&app), -1);

    begin();
    survey_sweep_around(&app, 2.0);
    check_str("unmeasured, it goes by the sweep's bin", s->from, "96001221");

    begin();
    measured_at(1500000.0);
    survey_sweep_around(&app, 2.0);
    check_str("never below a megahertz", s->from, "1M");
}

/* What a page has zoomed into, and back to the whole of it. */
static void test_a_sweep_of_the_zoomed_part(void) {
    struct survey_session *ss = &app.survey.session;

    begin();
    check_int("it starts",
              survey_sweep_zoom(&app, "93M", "96M", "0.20", 2.0), 0);
    check_close("from the edge on the page", ss->lower_hz, 93e6, 1.0);
    check_close("to the other one", ss->upper_hz, 96e6, 1.0);
    check_close("at the dwell in the field", ss->dwell_seconds, 0.20, 1e-9);
    check_int("not a second one on top",
              survey_sweep_zoom(&app, "94M", "95M", "0.20", 2.0), -1);
    survey_session_stop(ss, NULL);
    check_int("the wider one comes back", survey_sweep_back(&app), 0);
    check_close("whole", ss->upper_hz, 108e6, 1.0);
    check_str("and its range with it", app.survey.from, "88M");

    /* A narrower one still, refused: the wide one is still there to go to. */
    survey_sweep_zoom(&app, "93M", "96M", "0.20", 2.0);
    survey_session_stop(ss, NULL);
    check_int("a dwell too short is refused",
              survey_sweep_zoom(&app, "94M", "95M", "0.001", 2.0), -1);
    check_str("the fields still say what was swept", app.survey.from, "93M");
    check_str("the dwell too", app.survey.dwell, "0.20");
    check_int("and the wide one was not lost", survey_sweep_back(&app), 0);
    check_close("all of it", ss->upper_hz, 108e6, 1.0);

    begin();
    ss->state = SURVEY_SESSION_CONFIRMING;
    check_int("not while it is asking again",
              survey_sweep_zoom(&app, "93M", "96M", "0.20", 2.0), -1);
    check_close("which leaves the sweep alone", ss->lower_hz, 88e6, 1.0);

    memset(ss, 0, sizeof(*ss));
    check_int("there is nothing to zoom into before a sweep",
              survey_sweep_zoom(&app, "93M", "96M", "0.20", 2.0), -1);
}

static void test_the_waterfall_keeps_the_tuning(void) {
    begin();
    measured_at(94400000.0);
    check_int("it opens", survey_open_waterfall(&app, 2.0), 0);
    check_int("on the Scope", app.tab, TAB_SCOPE);
    check_int("clear of the DC spike, and left there",
              (int)app.applied.frequency_hz, 94100000);
    check_int("nothing owed", receiver_lease_depth(&app.lease), 0);

    begin();
    refuse = 1;
    measured_at(94400000.0);
    check_int("a refused tuning is a refusal",
              survey_open_waterfall(&app, 2.0), -1);
    check_int("still on the survey", app.tab, TAB_SURVEY);
    check_int("which still holds the receiver",
              receiver_lease_depth(&app.lease), 1);
    check_str("and says so", app.survey.session.status,
              "The receiver would not tune to 94.4000 MHz.");
}

/* What was asked for, in order, when a candidate measured at `hz` is opened
   in its decoder. The survey gives the receiver back first, every time. */
static const char *inspecting(double hz) {
    begin();
    measured_at(hz);
    check_int("it opens", survey_inspect(&app, 2.0), 0);
    check_int("in Decode", app.tab, TAB_DECODE);
    check_int("with the survey's claim given up",
              receiver_lease_depth(&app.lease), 0);
    return asked;
}

static void test_each_decoder(void) {
    char want[128];

    snprintf(want, sizeof(want), "tune 100000000, decode %d, tab %d, arfcn 69",
             DECODE_GSM, TAB_DECODE);
    check_str("GSM takes the nearest channel, and scans for no other",
              inspecting(948810000.0), want);

    snprintf(want, sizeof(want),
             "tune 100000000, decode %d, tab %d, tune 1090000000", DECODE_ADSB,
             TAB_DECODE);
    check_str("ADS-B has one frequency", inspecting(1090200000.0), want);

    /* The channel's centre, not the middle of the maximum. */
    snprintf(want, sizeof(want),
             "tune 100000000, decode %d, tune 796000000, tab %d", DECODE_LTE,
             TAB_DECODE);
    check_str("LTE is snapped to the raster, before the tab",
              inspecting(796037000.0), want);
    {
        int bands[LTE_BANDS_MAX];

        view_lte_bands(&app, bands);
        check_int("in the band the view will park in",
                  bands[app.lte.band_index], 20);
        inspecting(760000000.0);
        check_int("whichever band that is", bands[app.lte.band_index], 28);
    }

    /* Tuned first: entering FM outside band II starts a scan. */
    snprintf(want, sizeof(want),
             "tune 100000000, decode %d, fm 94412000, tab %d", DECODE_FM,
             TAB_DECODE);
    check_str("FM is tuned before the tab", inspecting(94412000.0), want);
}

static void test_what_is_refused(void) {
    begin();
    check_int("not before it is measured", survey_inspect(&app, 2.0), -1);
    measured_at(75000000.0);
    check_int("nor where nothing decodes", survey_inspect(&app, 2.0), -1);
    check_str("and nothing was moved", asked, "");
    check_int("from the survey", app.tab, TAB_SURVEY);

    app.survey.selected = -1;
    check_int("nothing selected, nothing opened",
              survey_open_waterfall(&app, 2.0), -1);
    app.survey.selected = 1;
    check_int("nor a candidate that is not there",
              survey_sweep_around(&app, 2.0), -1);

    /* A pass has borrowed the receiver from inside the survey's claim. */
    app.survey.selected = 0;
    app.survey.session.confirm.running = 1;
    app.survey.session.state = SURVEY_SESSION_CONFIRMING;
    check_int("nor under a confirmation pass",
              survey_open_waterfall(&app, 2.0), -1);
    check_str("still nothing moved", asked, "");

    /* A drift re-check has borrowed on top of the survey. */
    {
        struct receiver_lease_token drift = { 0 };

        begin();
        measured_at(94400000.0);
        receiver_borrow(&app, &drift, NULL);
        check_int("nor from under somebody else's loan",
                  survey_open_waterfall(&app, 2.0), -1);
        check_int("by either way out", survey_inspect(&app, 2.0), -1);
        check_str("with nothing moved", asked, "");
        check_int("until it is given back", receiver_return(&app, &drift), 0);
        check_int("and then it opens", survey_open_waterfall(&app, 2.0), 0);
    }

    begin();
    refuse = 1;
    measured_at(1090200000.0);
    check_int("a decoder that could not be tuned is a refusal",
              survey_inspect(&app, 2.0), -1);
}

static char why[200];

/* The page a command comes from may be showing something else, and nothing
   steps a sweep or a pass from any other screen. */
static void test_only_the_survey_moves_the_receiver(void) {
    static const struct { int tab, cal, set; } elsewhere[] = {
        { TAB_SCOPE, 0, 0 }, { TAB_DECODE, 0, 0 },
        { TAB_SURVEY, 1, 0 }, { TAB_SURVEY, 0, 1 },
    };
    size_t i;
    int k;

    for (i = 0; i < sizeof(elsewhere) / sizeof(elsewhere[0]); i++) {
        begin();
        app.tab = elsewhere[i].tab;
        app.cal.open = elsewhere[i].cal;
        app.set.open = elsewhere[i].set;
        for (k = 0; k < 8; k++) {
            int done = k == 0 ? survey_control_sweep(&app, "90M", "95M", "0.1",
                                                     2.0, why, sizeof(why))
                     : k == 1 ? survey_control_select(&app, 0, 2.0, why,
                                                      sizeof(why))
                     : k == 2 ? survey_control_ask(&app, 2.0, why, sizeof(why))
                     : k == 3 ? survey_control_watch(&app, 2.0, why,
                                                     sizeof(why))
                     : k == 4 ? survey_control_around(&app, "", 2.0, why,
                                                      sizeof(why))
                     : k == 5 ? survey_control_zoom(&app, "90M", "95M", "0.1",
                                                    2.0, why, sizeof(why))
                     : k == 6 ? survey_control_waterfall(&app, 2.0, why,
                                                         sizeof(why))
                              : survey_control_inspect(&app, 2.0, why,
                                                       sizeof(why));

            check_msg(done == -1, "control %d went on from screen %zu\n", k, i);
            check_str("and says so", why,
                      "the Survey is not the screen that is up");
        }
        check_str("nothing moved", asked, "");
        check_str("nor the range", app.survey.from, "88M");
    }
    begin();
    check_int("from its own screen it sweeps",
              survey_control_sweep(&app, "90M", "95M", "0.1", 2.0, why,
                                   sizeof(why)), 0);
    check_int("on the way", survey_session_sweeping(&app.survey.session), 1);
}

static void test_a_sweep_that_will_not_start_says_why(void) {
    begin();
    check_int("no such frequency",
              survey_control_sweep(&app, "abc", "95M", "0.1", 2.0, why,
                                   sizeof(why)), -1);
    check_str("in the session's words", why,
              "Use Hz or a K/M/G value, for example 88M");
}

/* A pass that is asking again has the receiver. */
static void test_what_waits_for_a_pass(void) {
    struct survey_session *ss = &app.survey.session;
    struct survey_session_event event;
    const char *wait = "still asking again; wait for it to finish";

    begin();
    ss->carrier_count = 1;
    ss->carriers[0].centre_hz = ss->carriers[0].power_centre_hz = 98000000.0;
    survey_session_confirm_all(ss, 2.0, &event);
    survey_obey(&app, &event);
    check_int("a pass runs", survey_session_confirming(ss), 1);
    check_int("no sweep over it",
              survey_control_sweep(&app, "90M", "95M", "0.1", 2.0, why,
                                   sizeof(why)), -1);
    check_str("which says to wait", why, wait);
    check_int("nor another candidate",
              survey_control_select(&app, 0, 2.0, why, sizeof(why)), -1);
    check_str("the same", why, wait);
    check_int("nor a watch",
              survey_control_watch(&app, 2.0, why, sizeof(why)), -1);
    check_str("the same again", why, wait);

    /* Under a calibration its claim is not the newest, and given up now it
       could not be returned: it would be left on the stack for good. */
    app.cal.open = 1;
    check_int("nor stopped under a calibration",
              survey_control_stop(&app, SURVEY_CONTROL_ASK, why, sizeof(why)),
              -1);
    check_int("so it goes on", survey_session_confirming(ss), 1);
    app.cal.open = 0;
    check_int("but by itself it is",
              survey_control_stop(&app, SURVEY_CONTROL_ASK, why, sizeof(why)),
              0);
    check_int("over", survey_session_confirming(ss), 0);
    check_true("its claim given back",
               !receiver_lease_token_active(&app.survey.confirm_lease_token));
    check_int("with nothing to stop it is no refusal",
              survey_control_stop(&app, SURVEY_CONTROL_ASK, why, sizeof(why)),
              0);
}

/* Whatever the picker offers can be typed, and is swept: the two fields read
   back to the allocation's own ends, on a receiver that goes past 32 bits. */
static void test_every_band_the_picker_offers(void) {
    int i, count, past = 0;

    begin();
    app.device.tune_lower_hz = 70e6;
    app.device.tune_upper_hz = 6e9;
    count = survey_band_count(app.device.tune_lower_hz,
                              app.device.tune_upper_hz);
    for (i = 0; i < count; i++) {
        const struct band_plan_entry *e = survey_band_at(
            i, app.device.tune_lower_hz, app.device.tune_upper_hz);
        struct survey_view *s = &app.survey;
        char text[32];
        double from, to;
        hertz back = 0;

        if (!e || survey_band_range(e, app.device.tune_lower_hz,
                                     app.device.tune_upper_hz, &from, &to) < 0) {
            check_true("it is there", 0);
            continue;
        }
        survey_format_hz(text, sizeof(text), hertz_of(from));
        check_msg(parse_frequency(text, &back) == 0 &&
                      fabs((double)back - from) <= 0.5,
                  "%s comes back as %.0f\n", text, (double)back);
        /* As the page writes them, and as a sweep takes them. */
        snprintf(s->from, sizeof(s->from), "%.6fM", from / 1e6);
        snprintf(s->to, sizeof(s->to), "%.6fM", to / 1e6);
        check_msg(survey_start(&app, 1.0) == 0 &&
                      fabs(s->session.plan.lower_hz - from) < 1.0 &&
                      fabs(s->session.plan.upper_hz - to) < 1.0,
                  "%.1f - %.1f MHz: %s\n", from / 1e6, to / 1e6,
                  s->session.status);
        survey_session_stop(&s->session, NULL);
        past += to > 4294967295.0;
    }
    check_true("some of them past 32 bits", past > 0);
}

int main(void) {
    test_every_band_the_picker_offers();
    test_only_the_survey_moves_the_receiver();
    test_a_sweep_that_will_not_start_says_why();
    test_what_waits_for_a_pass();
    test_a_sweep_around_and_back();
    test_a_sweep_of_the_zoomed_part();
    test_the_waterfall_keeps_the_tuning();
    test_each_decoder();
    test_what_is_refused();
    return check_report("the survey's controls, and where a candidate goes next");
}
