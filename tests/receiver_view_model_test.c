#include "check.h"

#include "runtime/app.h"
#include "runtime/acquisition.h"   /* SPECTRUM_TOP_DBFS */
#include "runtime/version.h"
#include "core/device_profile.h"
#include "core/nmea.h"
#include "runtime/receiver_clock.h"
#include "model/receiver_view_model.h"

#include <string.h>

/*
 * The shell's half of what a Viewer is told: which screen is showing, and
 * what the receiver is doing. It was six fields on the Scope's chart model
 * and is a type of its own (`.scratch/layer-boundaries/issues/03-*`, item
 * 4), so this suite needs neither a sample block nor a scatter history --
 * two plain structs in, one out.
 */

static void test_the_applied_state_passes_through(void) {
    struct receiver_applied applied;
    struct device_profile device;
    struct receiver_view_model rvm;

    memset(&applied, 0, sizeof(applied));
    memset(&device, 0, sizeof(device));
    applied.frequency_hz = 948400000;
    applied.sample_rate_hz = 2000000;
    applied.ppm = 7;
    applied.generation = 3;
    device.full_scale = 127.5f;

    receiver_view_model_build(&applied, &device, TAB_SCOPE, DECODE_FM, 0, 0, 0,
                              2048, -118.0f, &rvm);

    check_int("center_hz is the applied frequency", (long)rvm.center_hz,
              948400000);
    check_int("sample_rate_hz is the applied rate", (long)rvm.sample_rate_hz,
              2000000);
    check_int("ppm passes through", rvm.ppm, 7);
    check_int("tuning generation passes through",
              (long)rvm.tuning_generation, 3);
    check_close("full_scale passes through", rvm.full_scale, 127.5, 1e-6);
    check_int("the transform size passes through", rvm.fft_size, 2048);
    /* The waterfall's colour range: the floor is the receiver's (carried in),
       the top the one constant the window ever colours it with. */
    check_close("the waterfall floor passes through",
                rvm.waterfall_floor_dbfs, -118.0, 1e-6);
    check_close("the waterfall top is the spectrum top",
                rvm.waterfall_top_dbfs, SPECTRUM_TOP_DBFS, 1e-6);
    check_str("the screen is the tab's name", rvm.screen, "scope");
    /* The build's version, what the window draws in its corner, so a Viewer's
       footer can say which program it is a view of. */
    check_str("the version is the build's", rvm.version, SDRPROBE_VERSION);
}

/*
 * Zero in, zero out -- and the screen still named. A Viewer connecting
 * before the receiver has been opened gets `receiver_state` all the same,
 * and a blank `screen` there is a message no browser view matches.
 */
static void test_nothing_applied_yet(void) {
    struct receiver_applied applied;
    struct device_profile device;
    struct receiver_view_model rvm;

    memset(&applied, 0, sizeof(applied));
    memset(&device, 0, sizeof(device));
    memset(&rvm, 0xff, sizeof(rvm));

    receiver_view_model_build(&applied, &device, TAB_SURVEY, 0, 0, 0, 0, 0, 0.0f,
                              &rvm);

    check_int("center_hz is zero", (long)rvm.center_hz, 0);
    check_int("sample_rate_hz is zero", (long)rvm.sample_rate_hz, 0);
    check_int("tuning generation is zero", (long)rvm.tuning_generation, 0);
    check_str("the screen is named anyway", rvm.screen, "survey");
}

/*
 * Every screen this program has, spelled the way the wire spells it.
 *
 * `receiver_state` carries one `screen` name instead of the `tab` and
 * `decode` integers it used to, because a browser matching `tab === 2 &&
 * decode === 0` re-declares two of this program's enums in a second
 * language -- the shape that drew the survey's marks swapped for months
 * (`web-visualization/15`). The names are each browser view's own `id`, so
 * a wrong one here is a view that never matches and a panel that never
 * shows.
 *
 * Walked exhaustively rather than sampled: a decode kind added to the enum
 * without a name falls through to "decode", and this is what says so.
 */
static void test_every_screen_has_a_name(void) {
    struct named { int tab, decode; const char *want; };
    static const struct named cases[] = {
        { TAB_SURVEY, 0,             "survey" },
        { TAB_SCOPE,  0,             "scope"  },
        { TAB_DECODE, DECODE_FM,     "fm"     },
        { TAB_DECODE, DECODE_ADSB,   "adsb"   },
        { TAB_DECODE, DECODE_GSM,    "gsm"    },
        { TAB_DECODE, DECODE_LTE,    "lte"    },
        { TAB_DECODE, DECODE_NR,     "nr"     },
        { TAB_DECODE, DECODE_WIFI,   "wifi"   },
        { TAB_DECODE, DECODE_TETRA,  "tetra"  },
        { TAB_DECODE, DECODE_SRD,    "srd"    },
    };
    size_t i;
    char name[12];

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        receiver_screen_name(name, sizeof(name), cases[i].tab,
                             cases[i].decode, 0, 0, 0);
        check_msg(strcmp(name, cases[i].want) == 0,
                  "tab %d decode %d spells \"%s\", expected \"%s\"\n",
                  cases[i].tab, cases[i].decode, name, cases[i].want);
    }
    for (i = 0; i < DECODE_KIND_COUNT; i++)
        check_true("every decode view has a name",
                   decode_kind_name((int)i) != NULL);
    check_int("a name is its view", decode_kind_named("tetra"), DECODE_TETRA);
    check_int("and a tab's is not one", decode_kind_named("scope"), -1);
    check_int("nor is none", decode_kind_named(NULL), -1);
    /* The tab decides on the Decode tab and nowhere else: the Survey's name
       must not change with whatever decode kind was last chosen. */
    receiver_screen_name(name, sizeof(name), TAB_SURVEY, DECODE_SRD, 0, 0, 0);
    check_str("the survey is the survey whatever decode is remembered",
             name, "survey");
    /* And a decode kind past the end of the table is named, not indexed. */
    receiver_screen_name(name, sizeof(name), TAB_DECODE, 99, 0, 0, 0);
    check_str("an unknown decode kind falls back rather than reading past "
             "the table", name, "decode");
}

/*
 * An overlay is a screen, and it outranks the tab.
 *
 * Settings and Calibration are full-screen modals over whatever tab is
 * underneath (ADR-0008), so a Viewer told the tab would name the screen a
 * reader is *not* looking at -- and `viewForState()` would put the browser
 * on it (`web-visualization/17`).
 */
static void test_an_overlay_outranks_the_tab_underneath(void) {
    char name[16];

    receiver_screen_name(name, sizeof(name), TAB_DECODE, DECODE_LTE, 0, 0, 0);
    check_str("no overlay: the tab's own screen", name, "lte");

    receiver_screen_name(name, sizeof(name), TAB_DECODE, DECODE_LTE, 1, 0, 0);
    check_str("settings over it", name, "settings");

    receiver_screen_name(name, sizeof(name), TAB_SURVEY, DECODE_LTE, 0, 1, 0);
    check_str("calibration over it", name, "calibration");

    /* Both at once: settings wins, the same way the frame loop's input
       chain resolves it -- settings can be opened over calibration and not
       the other way round. */
    receiver_screen_name(name, sizeof(name), TAB_SCOPE, DECODE_FM, 1, 1, 0);
    check_str("settings can be opened over calibration, so it is on top",
              name, "settings");

    receiver_screen_name(name, sizeof(name), TAB_DECODE, DECODE_LTE, 0, 1, 1);
    check_str("and the GPS over a calibration that goes on", name, "gps");
}

/* What the correction is worth, as every tab says it. */
static void test_what_the_correction_is_worth(void) {
    struct calibration cal;
    struct receiver_view_model rvm;

    memset(&cal, 0, sizeof(cal));
    memset(&rvm, 0, sizeof(rvm));
    receiver_correction_build(&cal, 100.0, &rvm);
    check_str("nothing measured", rvm.correction, "not measured in this run");
    check_str("and no health claimed", rvm.correction_health, "unknown");

    cal.gsm_valid = 1;
    cal.gsm_ppm = 34;
    cal.gsm_arfcn = 113;
    cal.drift_health = CAL_HEALTH_GOOD;
    cal.drift_checked_at = 100.0;
    cal.drift_last_check_at = 125.0;   /* given up: not a check */
    receiver_correction_build(&cal, 130.0, &rvm);
    check_str("a GSM one, checked", rvm.correction,
              "+34 ppm from GSM ARFCN 113, checked 30 s ago");
    check_str("is good", rvm.correction_health, "good");
    receiver_correction_build(&cal, 700.0, &rvm);
    check_str("ten minutes on", rvm.correction,
              "+34 ppm from GSM ARFCN 113, checked 10 min ago");

    cal.drift_health = CAL_HEALTH_DRIFT;
    snprintf(cal.drift_notice, sizeof(cal.drift_notice), "drifted");
    receiver_correction_build(&cal, 700.0, &rvm);
    check_str("a drift is said", rvm.correction,
              "+34 ppm from GSM ARFCN 113, checked 10 min ago: drifted");

    memset(&cal, 0, sizeof(cal));
    cal.lte_valid = 1;
    cal.lte_ppm = 33;
    cal.lte_earfcn = 6200;
    rvm.ppm = 33;
    receiver_correction_build(&cal, 700.0, &rvm);
    check_str("an LTE one has no age", rvm.correction,
              "+33 ppm from LTE EARFCN 6200");
    cal.gps_valid = 1;
    cal.gps_ppm = 34;
    rvm.ppm = 34;
    receiver_correction_build(&cal, 700.0, &rvm);
    check_str("one from the GPS", rvm.correction,
              "+34 ppm from the GPS pulse");
    check_str("is good too", rvm.correction_health, "good");
    cal.drift_health = CAL_HEALTH_DRIFT;
    cal.drift_checked_at = 696.0;
    snprintf(cal.drift_notice, sizeof(cal.drift_notice), "off");
    receiver_correction_build(&cal, 700.0, &rvm);
    check_str("until a check says otherwise", rvm.correction_health, "drifting");
    check_str("and why", rvm.correction,
              "+34 ppm from the GPS pulse, checked 4 s ago: off");
    cal.drift_health = CAL_HEALTH_GOOD;
    cal.drift_notice[0] = '\0';
    rvm.ppm = 5;
    receiver_correction_build(&cal, 700.0, &rvm);
    check_str("one measured in another run, checked in this", rvm.correction,
              "+5 ppm, checked against the GPS pulse 4 s ago");
    cal.drift_health = CAL_HEALTH_UNKNOWN;
    cal.drift_checked_at = 0.0;
    receiver_correction_build(&cal, 700.0, &rvm);
    check_str("and one typed over it", rvm.correction,
              "not measured in this run");
}

/* A receiver that answers what the test says, and counts being asked. */
static struct device_clock told;
static int told_result, asked;

static int tell_clock(struct device_session *s, struct device_clock *out) {
    (void)s;
    asked++;
    *out = told;
    return told_result;
}

static void test_a_gps_sentence_gives_its_fix(void) {
    struct nmea_fix fix = { -1, -1, 0.0 };

    check_int("no fix is an answer", nmea_gga_fix(
        "$GPGGA,120000.00,,,,,0,00,99.99,,,,,,*65", &fix), 0);
    check_int("quality 0", fix.quality, 0);
    check_int("nothing in use", fix.satellites, 0);
    check_int("a fix, any talker", nmea_gga_fix(
        "$GNGGA,120000.00,0000.0,N,00000.0,E,1,09,0.9,1.0,M,,M,,*6E", &fix), 0);
    check_int("quality 1", fix.quality, 1);
    check_int("nine in use", fix.satellites, 9);
    check_int("another sentence is refused",
              nmea_gga_fix("$GPRMC,120000.00,V,,,,,,,,,,N*7E", &fix), -1);
    check_int("a cut one is refused",
              nmea_gga_fix("$GPGGA,120000.00,,,,,1", &fix), -1);
    check_int("an empty one is refused", nmea_gga_fix("", &fix), -1);
    check_int("and none at all", nmea_gga_fix(NULL, &fix), -1);
    check_int("with the last answer left alone", fix.satellites, 9);
}

static void test_what_the_clock_says(void) {
    struct device_backend backend;
    struct device_session source;
    struct receiver_clock clock;
    struct receiver_view_model rvm;

    memset(&backend, 0, sizeof(backend));
    memset(&clock, 0, sizeof(clock));
    memset(&rvm, 0, sizeof(rvm));
    source.backend = &backend;
    source.handle = &backend;

    receiver_clock_poll(&clock, &source, 0.0);
    receiver_clock_build(&clock, &rvm);
    check_str("a receiver that cannot tell says nothing", rvm.clock, "");

    backend.clock_status = tell_clock;
    memset(&clock, 0, sizeof(clock));
    memset(&told, 0, sizeof(told));
    snprintf(told.source, sizeof(told.source), "internal");
    told.has_gps = told.gps_answered = told.has_pulse = 1;
    told.pulse_at = 151398375;
    receiver_clock_poll(&clock, &source, 0.0);
    receiver_clock_build(&clock, &rvm);
    check_str("one look cannot tell a pulse", rvm.clock,
              "own crystal, GPS has no fix (0 satellites in use)");
    asked = 0;
    receiver_clock_poll(&clock, &source, 1.0);
    check_int("not asked again at once", asked, 0);
    receiver_clock_poll(&clock, &source, 5.0);
    receiver_clock_build(&clock, &rvm);
    check_str("a last pulse that stands still is none", rvm.clock,
              "own crystal, GPS has no fix (0 satellites in use), no pulse");

    check_int("there is a GPS without a fix", rvm.gps, 1);
    told.gps_fix = 1;
    told.gps_satellites = 9;
    told.pulse_at += 5000000000LL;
    receiver_clock_poll(&clock, &source, 10.0);
    receiver_clock_build(&clock, &rvm);
    check_str("one that moved is arriving", rvm.clock,
              "own crystal, GPS fix (9 satellites in use), pulse arriving");

    told.gps_answered = 0;
    told.has_pulse = 0;
    receiver_clock_poll(&clock, &source, 15.0);
    receiver_clock_build(&clock, &rvm);
    check_str("a silent GPS is said to be", rvm.clock,
              "own crystal, GPS not answering");
    asked = 0;
    receiver_clock_poll(&clock, &source, 70.0);
    check_int("and is left alone for longer", asked, 0);
    receiver_clock_poll(&clock, &source, 75.0);
    check_int("but not for good", asked, 1);

    memset(&told, 0, sizeof(told));
    snprintf(told.source, sizeof(told.source), "external");
    told.external = 1;
    receiver_clock_poll(&clock, &source, 200.0);
    receiver_clock_build(&clock, &rvm);
    check_str("a reference that is not there", rvm.clock,
              "external, not locked");
    told.locked = 1;
    receiver_clock_poll(&clock, &source, 210.0);
    receiver_clock_build(&clock, &rvm);
    check_str("and one that is", rvm.clock, "external, locked");

    told_result = -1;
    receiver_clock_poll(&clock, &source, 220.0);
    receiver_clock_build(&clock, &rvm);
    check_str("a refusal does not leave the last answer up", rvm.clock, "");
}

int main(void) {
    test_a_gps_sentence_gives_its_fix();
    test_what_the_clock_says();
    test_what_the_correction_is_worth();
    test_an_overlay_outranks_the_tab_underneath();
    test_the_applied_state_passes_through();
    test_nothing_applied_yet();
    test_every_screen_has_a_name();
    return check_report("the receiver's view model: the screen's name, "
                        "the applied tuning, and the clock and GPS");
}
