#define _POSIX_C_SOURCE 200809L

#include "check.h"
#include "fake_backend.h"

#include "model/gps_view_model.h"
#include "runtime/app.h"
#include "runtime/gps_clock.h"
#include "runtime/gps_history.h"
#include "runtime/runtime.h"

#include <string.h>

/*
 * What a GPS says, from its sentences to the tab. No position here is a real
 * one: they are round numbers in the sea.
 */

#define SECOND_NS 1000000000LL

/* A sentence with its checksum put on. */
static const char *sentence(const char *body) {
    static char out[160];
    unsigned char sum = 0;
    const char *p;

    for (p = body; *p; p++)
        sum ^= (unsigned char)*p;
    snprintf(out, sizeof(out), "$%s*%02X", body, sum);
    return out;
}

static void test_when_a_sentence_is_of(void) {
    check_true("the epoch's day, in its own count",
               nmea_rmc_utc(sentence("GPRMC,000000.00,A,,,,,,,010100,,,A")) ==
                   946684800LL * SECOND_NS);
    check_true("a leap day, and half a second",
               nmea_rmc_utc(sentence("GNRMC,235959.50,A,,,,,,,290228,,,A")) ==
                   1835481599LL * SECOND_NS + SECOND_NS / 2);
    check_true("the day after it",
               nmea_rmc_utc(sentence("GPRMC,000000,A,,,,,,,010328,,,A")) ==
                   1835481600LL * SECOND_NS);
    check_true("and a new year",
               nmea_rmc_utc(sentence("GPRMC,013355.00,V,,,,,,,020127,,,N")) ==
                   1798853635LL * SECOND_NS);
    check_true("a GPS that knows no time says none",
               nmea_rmc_utc(sentence("GPRMC,,V,,,,,,,,,,N")) < 0);
    check_true("a wrong checksum is no sentence",
               nmea_rmc_utc("$GPRMC,000000.00,A,,,,,,,010100,,,A*00") < 0);
    check_true("nor is a cut one",
               nmea_rmc_utc("$GPRMC,000000.00,A,,,,,,,0101") < 0);
    check_true("nor another kind",
               nmea_rmc_utc(sentence("GPGGA,000000.00,,,,,0,00,99.9")) < 0);
}

static void test_where_a_sentence_is_of(void) {
    struct nmea_position p;

    nmea_gga_position(sentence("GPGGA,120000.00,1030.0000,N,02015.0000,E,1,08,"
                               "1.1,12.5,M,50.0,M,,"), &p);
    check_int("with a fix it is known", p.known, 1);
    check_close("minutes are sixtieths", p.latitude, 10.5, 1e-9);
    check_close("and longitude has three digits of degrees", p.longitude,
                20.25, 1e-9);
    check_true("with a height", p.has_altitude);
    check_close("above the sea", p.altitude_m, 12.5, 1e-9);
    nmea_gga_position(sentence("GPGGA,120000.00,1030.0000,S,02015.0000,W,1,08,"
                               "1.1,-3.0,M,50.0,M,,"), &p);
    check_close("south is negative", p.latitude, -10.5, 1e-9);
    check_close("and west", p.longitude, -20.25, 1e-9);
    check_close("and below the sea", p.altitude_m, -3.0, 1e-9);
    nmea_gga_position(sentence("GPGGA,120000.00,1030.0000,N,02015.0000,E,0,00,"
                               "99.9,,,,,,"), &p);
    check_int("without a fix what it holds is not where it is", p.known, 0);
    check_close("and is not handed over", p.latitude, 0.0, 0.0);
    nmea_gga_position(sentence("GPGGA,120000.00,1030.0000,N,,,1,04,1.0,,,,,,"),
                      &p);
    check_int("half a position is none", p.known, 0);
    check_close("and its half is not kept", p.latitude, 0.0, 0.0);
}

/* Each has the checksum of what it says, so only its numbers are wrong. */
static void test_numbers_that_are_not(void) {
    static const char *const nowhere[] = {
        "GPGGA,120000.00,1060.0000,N,02015.0000,E,1,08,1.1,1.0,M,,M,,",
        "GPGGA,120000.00,9100.0000,N,02015.0000,E,1,08,1.1,1.0,M,,M,,",
        "GPGGA,120000.00,1030.0000,N,18100.0000,E,1,08,1.1,1.0,M,,M,,",
        "GPGGA,120000.00,1030e99,N,02015.0000,E,1,08,1.1,1.0,M,,M,,",
    };
    static const char *const heights[] = { "", "inf", "nan", "1e999", "-" };
    struct nmea_position p;
    struct nmea_fix fix = { 0, 0, 1.0 };
    char text[128];
    size_t n;

    for (n = 0; n < sizeof(nowhere) / sizeof(nowhere[0]); n++) {
        nmea_gga_position(sentence(nowhere[n]), &p);
        check_msg(!p.known, "known from %s\n", nowhere[n]);
    }
    for (n = 0; n < sizeof(heights) / sizeof(heights[0]); n++) {
        snprintf(text, sizeof(text), "GPGGA,120000.00,1030.0000,N,"
                 "02015.0000,E,1,08,9e999,%s,M,,M,,", heights[n]);
        nmea_gga_position(sentence(text), &p);
        check_msg(p.known && !p.has_altitude && p.altitude_m == 0.0,
                  "a height out of \"%s\"\n", heights[n]);
        check_int("the fix is still one", nmea_gga_fix(sentence(text), &fix),
                  0);
        check_close("without a dilution", fix.hdop, 0.0, 0.0);
    }
}

/* A computer `ahead_ns` ahead, a pulse `since` ago, and a sentence naming the
   moment `age` before it was read. */
static struct device_clock at_once(long long ahead_ns, long long since,
                                   long long age) {
    const long long now = 1798848000LL * SECOND_NS + since;  /* in GPS time */
    struct device_clock c;

    memset(&c, 0, sizeof(c));
    c.has_gps = c.gps_answered = c.gps_fix = c.has_pulse = c.has_now = 1;
    c.now_at = 77 * SECOND_NS + since;
    c.pulse_at = 77 * SECOND_NS;
    c.now_wall = now + ahead_ns;
    c.gps_utc = now - age;
    c.gps_utc_wall = c.now_wall;
    return c;
}

static void test_the_computers_clock(void) {
    static const long long since[] = { 1000000, 250000000, 500000000,
                                       999000000 };
    static const long long aheads[] = { 0, 600000, -600000, 700 * SECOND_NS,
                                        -700 * SECOND_NS };
    struct device_clock c;
    double offset = 9.0;
    size_t i, j;

    for (i = 0; i < 4; i++)
        for (j = 0; j < 5; j++) {
            c = at_once(aheads[j], since[i], 300000000);
            check_int("it can be told", gps_clock_offset(&c, &offset), 0);
            check_close("to the second and under it", offset,
                        (double)aheads[j] * 1e-9, 1e-6);
        }
    c = at_once(0, 400000000, 850000000);
    check_int("an old sentence still", gps_clock_offset(&c, &offset), 0);
    check_close("is of the same second", offset, 0.0, 1e-6);
    c = at_once(0, 400000000, 980000000);
    check_int("one that could be the next one's is refused",
              gps_clock_offset(&c, &offset), -1);
    /* The limit of it: nothing here tells this from a clock that is ahead. */
    c = at_once(0, 400000000, SECOND_NS + 300000000);
    gps_clock_offset(&c, &offset);
    check_close("one over a second old is a second out", offset, 1.0, 1e-6);
    /* The next pulse came after the clock was read, or was missed. */
    c = at_once(0, 1200000000, 300000000);
    check_int("a pulse over a second ago", gps_clock_offset(&c, &offset), 0);
    check_close("is told all the same", offset, 0.0, 1e-6);
    c = at_once(0, 400000000, 300000000);
    c.pulse_at -= 2 * SECOND_NS;
    check_int("a pulse that stopped", gps_clock_offset(&c, &offset), -1);
    c = at_once(0, 400000000, 300000000);
    c.gps_fix = 0;
    check_int("no fix, no time", gps_clock_offset(&c, &offset), -1);
    c = at_once(0, 400000000, 300000000);
    c.gps_utc = 0;
    check_int("and no sentence", gps_clock_offset(&c, &offset), -1);
}

static struct app app;
static struct gps_view_model view;
static struct gps_position_view position;
static double clock_now;

double monotonic_seconds(void) { return clock_now; }

/* The drift check's part, which has a suite of its own. */
void update_pulse_drift(struct app *a, double now) { (void)a; (void)now; }

/* How far out the crystal is, which the device's clock runs off. */
static double crystal_is;

static struct device_clock *gps(void) {
    return &fake_backend_state()->clock;
}

static void begin(void) {
    memset(&app, 0, sizeof(app));
    clock_now = 1000.0;
    crystal_is = -3.64;
    app.source.backend = fake_backend();
    app.source.backend->open(&app.source, 0, &app.device);
    app.applied.ppm = -3.64;
    fake_backend_state()->has_clock = 1;
    *gps() = at_once(600000, 300000000, 200000000);
    gps()->gps_satellites = 9;
    gps()->gps_hdop = 0.9;
}

static void look(int times) {
    while (times-- > 0) {
        long long ran = 5 * SECOND_NS + llround(5000.0 * crystal_is);

        clock_now += 5.0;
        gps()->pulse_at += ran;
        gps()->now_at += ran;
        gps()->now_wall += 5 * SECOND_NS;
        gps()->gps_utc += 5 * SECOND_NS;
        gps()->gps_utc_wall += 5 * SECOND_NS;
        update_gps(&app, clock_now);
    }
}

static void build(void) {
    gps_view_model_build(&app.clock, &app.gps.history, app.applied.ppm,
                         clock_now, &view);
}

static const struct gps_view_row *row_of(const char *label) {
    static const struct gps_view_row none = { "", "(no such row)", 0 };
    int i;

    for (i = 0; i < view.row_count; i++)
        if (strcmp(view.rows[i].label, label) == 0)
            return &view.rows[i];
    return &none;
}

static void test_a_fix(void) {
    begin();
    look(13);
    build();
    check_str("it has one", row_of("Fix")->text, "yes, for 60 s");
    check_int("which is good", row_of("Fix")->tone, GPS_TONE_GOOD);
    check_str("satellites", row_of("Satellites in use")->text, "9");
    check_str("how they are spread", row_of("HDOP")->text, "0.9");
    check_str("the time", row_of("UTC")->text, "2027-01-02 00:01:05");
    check_str("the pulse", row_of("Pulse")->text, "arriving");
    check_str("the crystal", row_of("Crystal")->text, "-3.64 ppm, slow");
    check_str("the correction agrees", row_of("Correction in force")->text,
              "-3.64 ppm, 0.00 ppm off");
    check_str("the computer", row_of("This computer")->text,
              "0.6 ms ahead of GPS");
    check_str("and nothing to do", view.advice, "");

    clock_now += 2.0;
    build();
    check_str("the time goes on between looks", row_of("UTC")->text,
              "2027-01-02 00:01:07");

    app.applied.ppm = 5.0;
    build();
    check_int("a correction that does not fit is bad",
              row_of("Correction in force")->tone, GPS_TONE_BAD);
    check_str("and says where to go", view.advice,
              "Frequencies read 8.6 ppm high. Measure on GPS, on the "
              "Calibration tab, would correct it.");
}

/* Just opened, the board's last pulse is from before it listened to the GPS:
   read on air as 7 to 212 ms out, and right from the next pulse on. */
static void test_the_first_look_has_no_pulse_yet(void) {
    begin();
    gps()->pulse_at -= 211000000;
    look(1);
    build();
    check_int("one look does not say what the clock is",
              view.points[0].have_clock, 0);
    gps()->pulse_at += 211000000;
    look(1);
    build();
    check_str("the next pulse does", row_of("This computer")->text,
              "0.6 ms ahead of GPS");
    check_int("and only its own look is drawn", view.points[0].have_clock, 0);
}

/* The dot and the tab are told of the crystal by one function. */
static void test_what_the_pulse_is_good_for(void) {
    double ppm = 0.0;

    begin();
    look(1);
    check_true("one look: not yet", !receiver_clock_believed(&app.clock) &&
                                        !receiver_clock_timed(&app.clock));
    look(1);
    check_true("two: it is timed", receiver_clock_believed(&app.clock) &&
                                       receiver_clock_timed(&app.clock));
    check_int("with too little to say of the crystal",
              receiver_clock_crystal(&app.clock, &ppm), 0);
    look(2);
    check_int("until there are three", receiver_clock_crystal(&app.clock, &ppm),
              3);
    check_close("which say", ppm, -3.64, 1e-3);
    look(30);
    check_int("a minute of them at most",
              receiver_clock_crystal(&app.clock, &ppm), 12);

    gps()->gps_fix = 0;
    look(1);
    check_int("without a fix a pulse still comes", app.clock.pulse,
              RECEIVER_PULSE_ARRIVING);
    check_true("and is good for nothing",
               !receiver_clock_believed(&app.clock) &&
                   !receiver_clock_timed(&app.clock) &&
                   !receiver_clock_crystal(&app.clock, &ppm));
    build();
    check_int("nor is it called good", row_of("Pulse")->tone, GPS_TONE_PLAIN);
    gps()->gps_fix = 1;
    look(1);
    check_true("with one again it begins a second",
               receiver_clock_believed(&app.clock));
    check_true("and is timed from the next", !receiver_clock_timed(&app.clock));
}

static void test_no_fix(void) {
    begin();
    gps()->gps_fix = 0;
    gps()->gps_satellites = 0;
    gps()->gps_hdop = 99.9;
    look(3);
    build();
    check_str("none", row_of("Fix")->text, "none, for 10 s");
    check_str("99.9 is not a reading", row_of("HDOP")->text, "--");
    check_str("its clock is not GPS time", row_of("UTC")->text, "needs a fix");
    check_str("nor the crystal measured", row_of("Crystal")->text,
              "needs a fix");
    check_str("nor the computer", row_of("This computer")->text,
              "needs a fix");
    check_int("the chart says so", view.points[0].fix, 0);
    check_int("and draws no crystal", view.points[0].have_crystal, 0);
    check_int("nor an HDOP", view.points[0].have_hdop, 0);
    gps_position_view_build(&app.clock, &position);
    check_int("it is nowhere", position.known, 0);
    check_str("and says why", position.note, "not known: the GPS has no fix");

    gps()->gps_answered = 0;
    look(1);
    build();
    check_str("one that stops answering is another thing", row_of("Fix")->text,
              "the GPS is not answering, for 0 s");
    look(5);
    check_int("and is asked less often", (int)app.gps.history.count, 4);
}

static void test_a_fix_lost_and_regained(void) {
    begin();
    gps()->position.known = 1;
    gps()->position.latitude = 10.5;
    look(20);
    gps_position_view_build(&app.clock, &position);
    check_int("known while it has one", position.known, 1);
    gps()->gps_fix = 0;
    look(4);
    build();
    check_str("lost", row_of("Fix")->text, "none, for 15 s");
    check_str("the crystal is no longer what it was", row_of("Crystal")->text,
              "needs a fix");
    gps_position_view_build(&app.clock, &position);
    check_int("the last place is not shown for this one", position.known, 0);
    check_close("nor carried", position.latitude, 0.0, 0.0);
    gps()->gps_fix = 1;
    look(1);
    build();
    check_str("back", row_of("Fix")->text, "yes, for 0 s");
    check_str("and timed afresh", row_of("Crystal")->text, "timing the pulse");
    check_int("one point a look", view.point_count, 25);
    check_int("with a fix before", view.points[19].fix, 1);
    check_int("none between", view.points[22].fix, 0);
    check_int("and one after", view.points[24].fix, 1);
    check_close("the newest is now", view.points[24].age, 0.0, 1e-9);
}

/* A day and a bit, with one bad reading in it. */
static void test_a_whole_day(void) {
    int i, high = 0, lost = 0, most = 0;
    double before;

    begin();
    look(1000);
    crystal_is = 9.0;
    look(1);
    crystal_is = -3.64;
    gps()->gps_fix = 0;
    look(1);
    gps()->gps_fix = 1;
    for (i = 0; i < GPS_HISTORY_LOOKS - 1002; i++) {
        look(1);
        if (i % 97)
            continue;
        build();
        most = view.point_count > most ? view.point_count : most;
    }
    check_true("the points always fit", most <= GPS_VIEW_POINTS && most > 150);
    build();
    for (i = 0; i < view.point_count; i++) {
        high += view.points[i].have_crystal && view.points[i].crystal_high > 8;
        lost += !view.points[i].fix;
    }
    check_int("a spike of one reading is still there", high, 1);
    check_int("and a fix lost for one", lost, 1);
    check_close("from the first look", view.points[0].age,
                (GPS_HISTORY_LOOKS - 48) * 5.0, 48 * 5.0);
    check_close("to the last", view.points[view.point_count - 1].age, 0.0,
                1e-9);
    before = view.points[1].age;
    look(5000);
    build();
    check_true("a day is as far back as it goes",
               view.points[0].age <= GPS_HISTORY_LOOKS * 5.0 &&
                   fabs(view.points[1].age - before) < 600.0);
    for (i = high = 0; i < view.point_count; i++)
        high += view.points[i].have_crystal && view.points[i].crystal_high > 8;
    check_int("and the spike has gone with its hour", high, 0);
}

static void test_who_has_the_tab(void) {
    begin();
    fake_backend_state()->has_clock = 0;
    update_gps(&app, clock_now);
    check_int("no GPS, no tab", open_gps(&app), -1);
    check_int("so it is not open", app.gps.open, 0);
    check_int("and nothing is kept", (int)app.gps.history.count, 0);
    build();
    check_int("nor shown", view.row_count + view.point_count, 0);

    begin();
    gps()->gps_fix = gps()->gps_answered = 0;
    update_gps(&app, clock_now);
    app.set.open = app.cal.open = app.cal.running = 1;
    app.tab = TAB_DECODE;
    app.decode = DECODE_LTE;
    check_int("one without a fix has it", open_gps(&app), 0);
    check_int("Settings is put away", app.set.open, 0);
    check_true("and what was running goes on",
               app.cal.open && app.cal.running && app.tab == TAB_DECODE &&
                   app.decode == DECODE_LTE);
    check_int("with the receiver left alone",
              fake_backend_state()->frequency_writes +
                  fake_backend_state()->rate_writes, 0);
    fake_backend_state()->has_clock = 0;
    clock_now += 61.0;
    update_gps(&app, clock_now);
    check_int("a GPS that is gone takes its tab with it", app.gps.open, 0);
}

int main(void) {
    test_when_a_sentence_is_of();
    test_where_a_sentence_is_of();
    test_numbers_that_are_not();
    test_the_computers_clock();
    test_a_fix();
    test_the_first_look_has_no_pulse_yet();
    test_what_the_pulse_is_good_for();
    test_no_fix();
    test_a_fix_lost_and_regained();
    test_a_whole_day();
    test_who_has_the_tab();
    return check_report("the GPS tab: sentences, clocks, a day of readings");
}
