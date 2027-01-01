#include "check.h"

#include "tech/fm_scan_session.h"

#include "core/sdr_dsp.h"

/*
 * The FM band scan's sequence over a made-up band, with no receiver: a tuning
 * is a number this file keeps, and refusing one is an answer it gives.
 */

#define RATE 2000000.0
#define BLOCK_SECONDS 0.0655

struct station {
    double hz;
    float dbfs;
    int stereo, rds;
    double says_its_name;   /* after this long, and 0 for never */
};

static struct fm_scan_session scan;
static const struct station *air;
static int air_count;
static double tuned_hz, tuned_at, clock_now, refuse_hz;
static double went[256];
static int tunings, finished, stays, lasts, heard_early;

static const struct station *here(void) {
    int i;

    for (i = 0; i < air_count; i++)
        if (fabs(air[i].hz - tuned_hz) < 1000.0)
            return &air[i];
    return NULL;
}

/* -100 dBFS with the stations standing out of it, 180 kHz wide each. */
static const float *spectrum(void) {
    static float bins[SDR_DSP_FFT_SIZE];
    int k, i;

    for (k = 0; k < SDR_DSP_FFT_SIZE; k++) {
        double hz = tuned_hz + ((k + 0.5) / SDR_DSP_FFT_SIZE - 0.5) * RATE;

        bins[k] = -100.0f;
        for (i = 0; i < air_count; i++)
            if (fabs(hz - air[i].hz) < 90000.0)
                bins[k] = air[i].dbfs;
    }
    return bins;
}

static void obey(const struct fm_scan_event *ev) {
    finished |= ev->finished;
    if (ev->finished)
        stays = ev->retune_hz > 0.0;
    if (ev->retune_hz <= 0.0)
        return;
    went[tunings++ % 256] = ev->retune_hz;
    if (fabs(ev->retune_hz - refuse_hz) < 1000.0) {
        fm_scan_session_refused(&scan, "no such tune");
        return;
    }
    tuned_hz = ev->retune_hz;
    tuned_at = clock_now;
    fm_scan_session_tuned(&scan, clock_now);
}

static int begin(const struct station *stations, int count, double rate) {
    struct fm_scan_event ev;
    int result;

    air = stations;
    air_count = count;
    tunings = finished = stays = lasts = heard_early = 0;
    clock_now = 50.0;
    tuned_hz = 1090e6;
    result = fm_scan_session_begin(&scan, rate, &ev);
    if (result == 0)
        obey(&ev);
    return result;
}

/* One pass of the loop, with a block every `every`th. */
static void pass(int with_block) {
    struct fm_scan_block block = { spectrum(), SDR_DSP_FFT_SIZE, tuned_hz,
                                   RATE };
    struct fm_scan_heard said = { 0 };
    struct fm_scan_event ev;

    fm_scan_session_tick(&scan, with_block ? &block : NULL, clock_now, &ev);
    if (ev.listen) {
        const struct station *on = here();
        double listened = clock_now - tuned_at;

        heard_early += listened < FM_SCAN_VISIT_SETTLE_SECONDS;
        lasts += ev.last;
        if (on) {
            said.stereo = on->stereo;
            said.rds = on->rds;
            said.pi_valid = on->rds;
            said.pi = on->rds ? (uint16_t)(on->hz / 1e5) : 0;
            if (on->says_its_name > 0.0 && listened >= on->says_its_name)
                snprintf(said.ps, sizeof(said.ps), "FM%.1f", on->hz / 1e6);
        }
        fm_scan_session_heard(&scan, &said, clock_now, &ev);
    }
    obey(&ev);
}

static void run_while(enum fm_scan_phase phase) {
    int i;

    for (i = 0; i < 20000 && scan.phase == phase; i++) {
        clock_now += BLOCK_SECONDS / 4.0;
        pass(i % 4 == 0);
    }
}

static void run_out(void) {
    run_while(FM_SCAN_SWEEP);
    run_while(FM_SCAN_VISIT);
    run_while(FM_SCAN_NAME);
    check_int("it ends", fm_scan_session_running(&scan), 0);
}

static const struct station BAND[] = {
    { 89.5e6, -60.0f, 1, 1, 2.0 },      /* says its name in time */
    { 94.4e6, -40.0f, 1, 0, 0.0 },      /* the loudest, and no RDS */
    { 97.4e6, -55.0f, 0, 1, 0.3 },      /* named while it is being visited */
    { 103.0e6, -70.0f, 1, 1, 0.0 },     /* RDS, but never a whole name */
};

static void test_a_whole_scan(void) {
    int i;

    check_int("the raster has as many channels as it holds",
              fm_scan_channel_count(), FM_SCAN_CHANNELS);
    begin(BAND, 4, RATE);
    check_int("it sweeps first", scan.phase, FM_SCAN_SWEEP);
    check_close("from the bottom of the band", went[0], 88.3e6, 1.0);
    run_while(FM_SCAN_SWEEP);
    check_int("thirteen steps and the first visit", tunings, 14);
    for (i = 1; i < 13; i++)
        check_close("each a window on", went[i] - went[i - 1], 1.6e6, 1.0);
    check_int("one row for each carrier", scan.found_count, 4);
    for (i = 0; i < 4 && i < scan.found_count; i++)
        check_close("where it is", scan.found[i].frequency_hz, BAND[i].hz,
                    1.0);
    run_out();
    check_int("nothing is heard before the tuner settles", heard_early, 0);
}

static void test_what_each_station_said(void) {
    double name_pass[4];
    int i, first;

    begin(BAND, 4, RATE);
    run_while(FM_SCAN_SWEEP);
    run_while(FM_SCAN_VISIT);
    first = tunings - 1;
    check_int("then it asks for names", scan.phase, FM_SCAN_NAME);
    for (i = 0; i < 4; i++) {
        check_int("stereo", scan.found[i].heard.stereo, BAND[i].stereo);
        check_int("RDS", scan.found[i].heard.rds, BAND[i].rds);
        check_int("and its identification", scan.found[i].heard.pi,
                  BAND[i].rds ? (int)(BAND[i].hz / 1e5) : 0);
    }
    check_str("one names itself on the visit", scan.found[2].heard.ps,
              "FM97.4");
    run_while(FM_SCAN_NAME);
    for (i = 0; i < 4; i++)
        name_pass[i] = first + i < tunings ? went[first + i] : 0.0;
    check_close("the first with RDS and no name", name_pass[0], 89.5e6, 1.0);
    check_close("not the one without RDS, nor the named one", name_pass[1],
                103.0e6, 1.0);
    check_close("and it stays on the loudest", name_pass[2], 94.4e6, 1.0);
    check_int("which is the last tuning", tunings, first + 3);
    check_int("to stay", stays, 1);
    check_str("the one that says it is named", scan.found[0].heard.ps,
              "FM89.5");
    check_str("the one that does not is not", scan.found[3].heard.ps, "");
    check_int("its RDS is kept", scan.found[3].heard.rds, 1);
    check_str("it says what it came to", scan.status,
              "4 carriers, 3 in stereo, 3 carrying RDS, 2 named. "
              "Listening to the strongest.");
    check_int("each visit, and the name that never came, is closed", lasts, 5);
}

/* A name is waited for only until it is heard. */
static void test_a_name_costs_what_it_takes(void) {
    static const struct station one[] = { { 89.5e6, -50.0f, 1, 1, 2.0 } };
    double began;

    begin(one, 1, RATE);
    run_while(FM_SCAN_SWEEP);
    run_while(FM_SCAN_VISIT);
    began = clock_now;
    run_while(FM_SCAN_NAME);
    check_str("heard", scan.found[0].heard.ps, "FM89.5");
    check_close("in the two seconds it took", clock_now - began, 2.0, 0.1);
}

static void test_an_empty_band(void) {
    begin(NULL, 0, RATE);
    run_out();
    check_int("it ends by itself", finished, 1);
    check_int("with nowhere to stay", stays, 0);
    check_str("and says so", scan.status, "No carriers found.");

    begin(BAND, 4, RATE);
    while (scan.phase == FM_SCAN_SWEEP) {
        /* A block only when each step is already over. */
        clock_now += 0.5;
        pass(1);
    }
    check_str("a sweep that heard nothing says that", scan.status,
              "The sweep measured nothing.");
}

static void test_a_refused_tuning(void) {
    begin(BAND, 4, RATE);
    refuse_hz = 91.5e6;
    run_out();
    check_int("in the sweep it is over", tunings, 3);
    check_str("and says where and why", scan.status,
              "The receiver would not tune to 91.5 MHz: no such tune");

    refuse_hz = 0.0;
    begin(BAND, 4, RATE);
    run_while(FM_SCAN_SWEEP);
    refuse_hz = scan.found[1].frequency_hz;
    run_out();
    check_int("on a visit too", scan.found_count, 4);
    check_int("nothing is credited to the one it could not hear",
              scan.found[1].heard.stereo, 0);
    refuse_hz = 0.0;
}

static void test_stopping(void) {
    struct fm_scan_event ev;

    begin(BAND, 4, RATE);
    run_while(FM_SCAN_SWEEP);
    fm_scan_session_stop(&scan);
    check_int("it is over", fm_scan_session_running(&scan), 0);
    check_str("what it found stays", scan.status,
              "Stopped; 4 carriers found.");
    clock_now += 10.0;
    fm_scan_session_tick(&scan, NULL, clock_now, &ev);
    check_true("and it asks for nothing more",
               ev.retune_hz == 0.0 && !ev.listen && !ev.finished);
    fm_scan_session_clear(&scan);
    check_int("until it is forgotten", scan.found_count, 0);
    fm_scan_session_stop(&scan);
    check_str("stopping nothing says nothing", scan.status, "");

    check_int("a rate too low", begin(BAND, 4, 500000.0), -1);
    check_str("is refused in words", scan.status,
              "The sample rate is too low to sweep the band.");
    check_int("and does not run", fm_scan_session_running(&scan), 0);
}

int main(void) {
    test_a_whole_scan();
    test_what_each_station_said();
    test_a_name_costs_what_it_takes();
    test_an_empty_band();
    test_a_refused_tuning();
    test_stopping();
    return check_report("the FM band scan, pass by pass");
}
