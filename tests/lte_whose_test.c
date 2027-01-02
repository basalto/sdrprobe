#define _POSIX_C_SOURCE 200809L

#include "check.h"

#include <math.h>
#include "lte_si_stub.h"

#include "runtime/app.h"
#include "runtime/runtime.h"

/*
 * The LTE band scan as the program runs it: the receiver goes where the scan
 * wants it, the SIB1 read borrows the wide rate and gives it back, and a scan
 * stopped or left in the middle leaves nothing behind. What the scan decides is
 * lte_scan_session_test.c's.
 */

#define NARROW 1920000u
#define WIDE 15360000u

/* What is on the air at one frequency. */
struct carrier {
    hertz hz;
    int pci;
    int appears_at;         /* the first look that finds it */
    int broadcast;          /* its broadcast reads */
    int extended;
    int message;            /* and its SIB1 */
};

static struct app app;
static const struct carrier *air;
static int air_count, looks_here, refuse_wide, recording, retunes_wide;
static int looked_while_wide, looked_under, others_told;
static uint32_t refuse_at;
static int neighbour, neighbour_from, neighbour_reads;
static double clock_now;
static struct si_schedule listed;

double monotonic_seconds(void) { return clock_now; }

void debug_log_write(const char *keyword, const char *fmt, ...) {
    (void)keyword;
    (void)fmt;
}

/* How long the tuner takes to move. */
static double a_move_takes;

int retune_receiver_at_rate(struct app *a, hertz frequency, uint32_t rate,
                            double ppm) {
    (void)ppm;
    if (frequency == refuse_at)
        return -1;
    if (rate == WIDE) {
        if (refuse_wide)
            return -1;
        retunes_wide++;
    }
    clock_now += a_move_takes;
    if (a->applied.frequency_hz != frequency)
        looks_here = 0;
    a->applied.frequency_hz = frequency;
    a->applied.sample_rate_hz = rate;
    return 0;
}

int retune_receiver(struct app *a, hertz frequency, double ppm) {
    return retune_receiver_at_rate(a, frequency, a->applied.sample_rate_hz,
                                   ppm);
}

int acquisition_recording_status(struct acquisition *acq, uint64_t *bytes,
                                 char *path, size_t size) {
    (void)acq; (void)bytes; (void)path; (void)size;
    return recording;
}

static const struct carrier *here(void) {
    int i;

    for (i = 0; i < air_count; i++)
        if (air[i].hz == app.applied.frequency_hz)
            return &air[i];
    return NULL;
}

/* The cell when it is there, and a neighbour on every carrier: only the one
   listed is asked. */
static int cells_here(double sample_rate, struct lte_cell *cells) {
    const struct carrier *c = here();

    looked_while_wide |= sample_rate != NARROW;
    looks_here++;
    memset(cells, 0, 2 * sizeof(*cells));
    if (!c)
        return 0;
    cells[0].pci = cells[1].pci = 500;
    if (looks_here < c->appears_at)
        return neighbour;
    cells[0].pci = c->pci;
    cells[0].extended_cp = c->extended;
    cells[0].pss_correlation = c->pci / 100.0f;
    return 1 + neighbour;
}

static int broadcast_reads(const struct lte_cell *cell, struct lte_mib *out) {
    const struct carrier *c = here();

    memset(out, 0, sizeof(*out));
    out->bandwidth_prb = 50;
    if (cell->pci == 500)
        return looks_here >= neighbour_from && looks_here <= neighbour_reads;
    return c && c->broadcast;
}

int lte_cells_read(const float *i_samples, const float *q_samples,
                   size_t count, double sample_rate, float full_scale,
                   struct lte_remainder *under,
                   struct lte_cell_read out[LTE_CELLS_READ_MAX]) {
    struct lte_cell cells[2];
    int found = cells_here(sample_rate, cells), i;

    (void)i_samples; (void)q_samples; (void)count; (void)full_scale;
    looked_under += under != NULL;
    for (i = 0; i < found; i++) {
        out[i].cell = cells[i];
        out[i].read = broadcast_reads(&cells[i], &out[i].mib);
    }
    return found;
}

int lte_rate_factor(int prb) { (void)prb; return 8; }

int lte_sib1_find(const struct lte_sib1_samples *in,
                  const struct lte_control_config *cfg,
                  const struct lte_sib1_others *others,
                  double frequency_offset_hz, struct lte_sib1_work *work,
                  struct lte_sib1_combine *combine,
                  struct lte_sib1_block *out) {
    const struct carrier *c = here();

    (void)frequency_offset_hz; (void)work; (void)combine;
    memset(out, 0, sizeof(*out));
    others_told += in->rate == WIDE && others->count == 1 &&
                   others->cell[0].pci == 500 && cfg->pci != 500;
    return in->rate == WIDE ? c && c->message : -1;
}

/* The tracking area says which cell answered. */
int lte_sib1_parse(const uint8_t *bits, int count,
                   struct lte_sib1_message *out) {
    (void)bits; (void)count;
    memset(out, 0, sizeof(*out));
    out->tracking_area = here()->pci;
    out->schedule = listed;
    return 1;
}

/* A band of channels 100 kHz apart from 796 MHz. */
static const struct lte_band BAND = { .band = 20, .earfcn_low = 6200,
                                      .earfcn_high = 6619 };

int lte_bands_reachable(double lower_hz, double upper_hz, int *out, int max) {
    (void)lower_hz; (void)upper_hz; (void)max;
    out[0] = 20;
    return 1;
}

const struct lte_band *lte_band_for_earfcn(unsigned int earfcn) {
    (void)earfcn;
    return NULL;
}

int nr_view_bands(const struct app *a, int out[NR_BANDS_MAX]) {
    (void)a;
    (void)out;
    return 0;
}

const struct lte_band *lte_band_for_number(int number) {
    return number == 20 ? &BAND : NULL;
}

int lte_earfcn_downlink_hz(unsigned int earfcn, hertz *frequency_hz) {
    *frequency_hz = 796000000u + (earfcn - 6200) * 100000u;
    return 1;
}

/* update_lte()'s own, of which only whether it feeds the session is asked. */
static int fed, picked_pci;
int lte_earfcn_for_hz(double hz) { (void)hz; return 0; }
int lte_rate_multiple(double rate) {
    return fmod(rate, NARROW) == 0.0 ? (int)(rate / NARROW) : 0;
}
size_t lte_narrow_add(struct lte_narrow_run *run,
                      const struct lte_sib1_samples *in) {
    (void)run; (void)in;
    return 0;
}
void lte_session_pick(struct lte_session *s, hertz carrier_hz, int pci) {
    (void)s; (void)carrier_hz;
    picked_pci = pci;
}
int lte_session_feed(struct lte_session *s, const float *i_samples,
                     const float *q_samples, size_t pair_count,
                     double sample_rate, float full_scale,
                     const struct lte_place *place, double now,
                     struct lte_remainder *room, struct lte_trace *trace,
                     struct lte_session_event *out) {
    (void)room;
    (void)s; (void)i_samples; (void)q_samples; (void)pair_count;
    (void)sample_rate; (void)full_scale; (void)place; (void)now; (void)trace;
    memset(out, 0, sizeof(*out));
    fed++;
    return 0;
}

static void begin(const struct carrier *carriers, int count) {
    memset(&app, 0, sizeof(app));
    receiver_lease_reset(&app.lease);
    air = carriers;
    air_count = count;
    refuse_wide = recording = retunes_wide = looked_while_wide = 0;
    looked_under = others_told = 0;
    refuse_at = 0;
    neighbour = 1;
    neighbour_from = 0;
    neighbour_reads = 1000;
    clock_now = 50.0;
    app.receiver_mode = 1;
    app.device.rate_max_hz = 61440000;
    app.applied.sample_rate_hz = NARROW;
    app.frame.pair_count = SAMPLE_BLOCK_PAIRS;
}

/* Steps of a scan until it is over, or has borrowed the wide rate. */
static void scan_until(int wide) {
    int steps;

    for (steps = 0; steps < 20000 && lte_scan_session_running(&app.lte.scan) &&
                    !(wide && app.applied.sample_rate_hz == WIDE); steps++) {
        clock_now += 0.068;
        update_lte_scan(&app, clock_now, 1);
    }
    check_true("the scan gets there", steps < 20000);
}

/* A scan that lists every carrier, as far as its last pass. The air is then
   as the test has it. */
static void to_last_pass(void) {
    static struct carrier easy[8];
    const struct carrier *then = air;
    int beside = neighbour, i;

    for (i = 0; i < air_count; i++) {
        easy[i] = then[i];
        easy[i].appears_at = easy[i].broadcast = 1;
        easy[i].extended = 0;
    }
    air = easy;
    neighbour = 0;
    check_int("began", lte_scan_begin(&app, 20, LTE_SCAN_FOR_OPERATORS,
                                      clock_now), 0);
    for (i = 0; i < 20000 && app.lte.scan.phase != LTE_SCAN_WHOSE; i++) {
        clock_now += 0.068;
        update_lte_scan(&app, clock_now, 1);
    }
    check_int("every cell listed", app.lte.scan.found_count, air_count);
    air = then;
    neighbour = beside;
    looks_here = 0;
}

/* That pass, a block every 68 ms or none at all. The seconds it took. */
static double run(int have_block) {
    double began;
    int steps;

    to_last_pass();
    began = clock_now;
    for (steps = 0; steps < 5000 && lte_scan_session_running(&app.lte.scan);
         steps++) {
        clock_now += 0.068;
        update_lte_scan(&app, clock_now, have_block);
    }
    check_true("the pass ends", steps < 5000);
    check_int("at the narrow rate", (long)app.applied.sample_rate_hz, NARROW);
    check_int("nothing claimed", receiver_lease_depth(&app.lease), 0);
    return clock_now - began;
}

/* The row of the `i`-th carrier. */
static struct lte_found_cell *row(int i) {
    static struct lte_found_cell none;
    int k;

    for (k = 0; k < app.lte.scan.found_count; k++)
        if (app.lte.scan.found[k].frequency_hz == air[i].hz)
            return &app.lte.scan.found[k];
    return &none;
}
static int whose(int i) { return (int)row(i)->whose; }

static void test_each_cell_is_asked(void) {
    static const struct carrier band[] = {
        { 796000000, 28, 1, 1, 0, 1 },
        { 806000000, 59, 7, 1, 0, 1 },      /* missing from most blocks */
        { 816000000, 28, 1, 1, 0, 1 },      /* one identity, two carriers */
    };
    double took;
    int i;

    begin(band, 3);
    took = run(1);
    for (i = 0; i < 3; i++) {
        check_int("read", whose(i), LTE_WHOSE_READ);
        check_int("its own answer", row(i)->sib1.tracking_area, band[i].pci);
        check_int("and its broadcast has read", row(i)->read, 1);
    }
    check_int("one excursion a cell", retunes_wide, 3);
    check_int("no search at the wide rate", looked_while_wide, 0);
    check_int("each read knowing of the cell beside it", others_told, 3);
    check_msg(took < 3.0, "three cells took %.1f s", took);
}

static void test_why_there_is_no_answer(void) {
    static const struct carrier band[] = { { 796000000, 5, 1, 1, 0, 1 } };

    begin(band, 1);
    app.device.rate_max_hz = 3200000;
    run(1);
    check_int("out of reach", whose(0), LTE_WHOSE_OUT_OF_REACH);

    begin(band, 1);
    refuse_wide = 1;
    run(1);
    check_int("refused", whose(0), LTE_WHOSE_REFUSED);

    /* A recording is not cut short for this, so the question is never put. */
    begin(band, 1);
    recording = 1;
    run(1);
    check_int("not asked", whose(0), LTE_WHOSE_UNASKED);
}

/* A stream that stops, before a cell is found and in the middle of a read. */
static void test_no_blocks(void) {
    static const struct carrier band[] = { { 796000000, 3, 1, 1, 0, 0 } };
    int steps;

    begin(band, 1);
    run(0);
    check_int("never asked", whose(0), LTE_WHOSE_UNASKED);

    begin(band, 1);
    to_last_pass();
    scan_until(1);
    check_int("reading", (long)app.applied.sample_rate_hz, WIDE);
    for (steps = 0; lte_scan_session_running(&app.lte.scan) && steps < 5000;
         steps++) {
        clock_now += 0.068;
        update_lte_scan(&app, clock_now, 0);
    }
    check_true("given up", steps < 5000);
    check_int("and the rate is back", (long)app.applied.sample_rate_hz,
              NARROW);
    check_int("as a read that failed", whose(0), LTE_WHOSE_UNREAD);
}

/* Calibration opened and closed again, while the cell is looked for and while
   its message is read. It gives the rate back and moves the receiver. */
static void test_held_still(void) {
    static const struct carrier band[] = { { 796000000, 3, 4, 1, 0, 1 } };
    int wide, steps;

    for (wide = 0; wide < 2; wide++) {
        begin(band, 1);
        to_last_pass();
        for (steps = 0; steps < 200 && (wide
                 ? app.applied.sample_rate_hz == NARROW
                 : app.lte.scan.looks.taken < 2); steps++) {
            clock_now += 0.068;
            update_lte_scan(&app, clock_now, 1);
        }
        check_true("under way", steps < 200);
        lte_sib1_give_back(&app);
        retune_receiver(&app, 950000000, 0.0);
        clock_now += 20.0;
        scan_until(0);
        check_int("and still read", whose(0), LTE_WHOSE_READ);
    }
}

/* A scan that cannot go on says why, in the receiver's words. */
static void test_a_tuning_refused(void) {
    static const struct carrier band[] = { { 796000000, 1, 1, 1, 0, 1 } };

    begin(band, 1);
    refuse_at = 796000000;
    strcpy(app.receiver_error, "no lock");
    check_int("it did not begin", lte_scan_begin(&app, 20,
              LTE_SCAN_FOR_OPERATORS, clock_now), -1);
    check_str("and why", app.lte.scan.problem,
              "The receiver would not tune to 796.0 MHz: no lock");
    check_int("a band out of reach is another matter", lte_scan_begin(&app, 7,
              LTE_SCAN_FOR_OPERATORS, clock_now), -1);
    check_str("with nothing refused", app.lte.scan.problem, "");

    refuse_at = 797000000;
    check_int("begins", lte_scan_begin(&app, 20, LTE_SCAN_FOR_OPERATORS,
                                       clock_now), 0);
    scan_until(0);
    check_str("nor in the middle", app.lte.scan.problem,
              "The receiver would not tune to 797.0 MHz: no lock");
    check_int("where the receiver stays", (long)app.applied.frequency_hz,
              796000000);
    lte_choose_band(&app, 0);
    check_str("another band has nothing to do with it", app.lte.scan.problem,
              "");
}

/* No block is searched for the view while a scan runs, so what its charts had
   would be sent again all the way through it. */
static void test_a_scan_takes_the_charts_with_the_cell(void) {
    static const struct carrier band[] = { { 796000000, 1, 1, 1, 0, 1 } };
    struct lte_session *s = &app.lte.session;
    int way;

    for (way = 0; way < 2; way++) {
        begin(band, 1);
        s->cell_valid = s->mib_valid = 1;
        s->measured.ports_valid = app.lte.trace.valid = 1;
        if (way == 0)
            lte_scan_begin(&app, 20, LTE_SCAN_FOR_OPERATORS, clock_now);
        else
            lte_choose_band(&app, 0);
        check_int("the cell is gone", s->cell_valid || s->mib_valid, 0);
        check_int("its search with it", app.lte.trace.valid, 0);
        check_int("and its antennas", s->measured.ports_valid, 0);
        scan_stop(&app);
    }
}

static void test_a_whole_scan(void) {
    static const struct carrier band[] = {
        { 796000000, 28, 1, 1, 0, 1 },
        { 798000000, 59, 1, 1, 0, 1 },
    };
    struct lte_scan_session *scan = &app.lte.scan;
    const struct lte_sib1_cell *cell;
    int i;

    begin(band, 2);
    neighbour = 0;
    check_int("began", lte_scan_begin(&app, 20, LTE_SCAN_FOR_OPERATORS,
                                      clock_now), 0);
    check_int("with nothing listed", scan->found_count, 0);
    scan_until(0);
    check_int("both cells", scan->found_count, 2);
    check_int("the stronger first", scan->found[0].pci, 59);
    check_int("read", whose(0), LTE_WHOSE_READ);
    check_int("and the other", whose(1), LTE_WHOSE_READ);
    check_int("each with its own", scan->found[1].sib1.tracking_area, 28);
    check_true("having looked under them", looked_under >= 40);
    check_int("left on the first", scan->selected, 0);
    check_int("which is nobody's pick", picked_pci, -1);
    scan_select(&app, 1);
    check_int("a row chosen is one", picked_pci, 28);
    scan_select(&app, 0);
    check_int("tuned there", (long)app.applied.frequency_hz, 798000000);
    check_int("at the narrow rate", (long)app.applied.sample_rate_hz, NARROW);

    begin(band, 2);
    neighbour = 0;
    lte_scan_begin(&app, 20, LTE_SCAN_FOR_CARRIERS, clock_now);
    scan_until(0);
    check_int("a scan for carriers finds them", scan->found_count, 2);
    check_int("and never borrows", retunes_wide, 0);
    check_int("or looks under what it found", looked_under, 0);
    check_int("or asks", whose(0), LTE_WHOSE_UNASKED);

    begin(band, 2);
    neighbour = 0;
    lte_scan_begin(&app, 20, LTE_SCAN_FOR_OPERATORS, clock_now);
    scan_until(1);
    scan_stop(&app);
    check_int("stopped while reading", (long)app.applied.sample_rate_hz,
              NARROW);
    check_int("nothing claimed", receiver_lease_depth(&app.lease), 0);
    check_int("not running", lte_scan_session_running(&app.lte.scan), 0);
    check_int("the cells stay", scan->found_count, 2);
    check_int("in order", scan->found[0].pci, 59);
    check_int("and were not asked", whose(1), LTE_WHOSE_UNASKED);

    /* Stopped after the block that answered, before the scan looked. */
    begin(band, 1);
    to_last_pass();
    for (i = 0; i < 200 && !(cell = lte_sib1_session_current(&app.lte.sib1),
                             cell && cell->outcome == LTE_SIB1_ANSWERED);
         i++) {
        clock_now += 0.068;
        update_lte_scan(&app, clock_now, 1);
    }
    check_int("not looked at yet", whose(0), LTE_WHOSE_UNASKED);
    scan_stop(&app);
    check_int("the answer is kept", whose(0), LTE_WHOSE_READ);

    begin(band, 2);
    app.applied.frequency_hz = 100000000;
    app.applied.sample_rate_hz = 2000000;
    enter_lte(&app, 0.0);
    lte_scan_begin(&app, 20, LTE_SCAN_FOR_OPERATORS, clock_now);
    scan_until(1);
    leave_lte(&app);
    check_int("leaving goes home", (long)app.applied.frequency_hz, 100000000);
    check_int("at the operator's rate", (long)app.applied.sample_rate_hz,
              2000000);
    check_int("with nothing running",
              lte_scan_session_running(&app.lte.scan), 0);
}

/* The page reads the cell it is on by itself, and may do better. */
static void test_an_answer_after_the_scan(void) {
    static const struct carrier band[] = {
        { 796000000, 3, 1, 1, 0, 0 },
        { 806000000, 3, 1, 1, 0, 0 },
    };
    struct lte_sib1_session *s = &app.lte.sib1;

    begin(band, 2);
    run(1);
    lte_scan_session_keep_answer(&app.lte.scan, s);
    check_int("nothing new", whose(1), LTE_WHOSE_UNREAD);
    s->cells[s->current].outcome = LTE_SIB1_ANSWERED;
    s->cells[s->current].message.tracking_area = 7;
    lte_scan_session_keep_answer(&app.lte.scan, s);
    check_int("listed", whose(1), LTE_WHOSE_READ);
    check_int("with what it said", row(1)->sib1.tracking_area,
              7);
    check_int("and not on another carrier", whose(0), LTE_WHOSE_UNREAD);

    /* What it said of 5G stays through a try that has not got as far. */
    row(1)->nr.list_state = LTE_SI_READ;
    row(1)->nr.sib24.count = 2;
    s->cells[s->current].nr.offer_state = LTE_SI_READING;
    s->cells[s->current].nr.list_state = LTE_SI_READING;
    lte_scan_session_keep_answer(&app.lte.scan, s);
    check_int("an answer stays under way", row(1)->nr.list_state,
              LTE_SI_READ);
    check_int("and nothing is left as being read",
              row(1)->nr.offer_state, LTE_SI_UNASKED);
    s->cells[s->current].nr.offer_state = LTE_SI_MISSED;
    s->cells[s->current].nr.list_state = LTE_SI_MISSED;
    lte_scan_session_keep_answer(&app.lte.scan, s);
    check_int("and when it is missed", row(1)->nr.sib24.count,
              2);
    check_int("which is said where there was none",
              row(1)->nr.offer_state, LTE_SI_MISSED);
    s->cells[s->current].nr.list_state = LTE_SI_READ;
    s->cells[s->current].nr.sib24.count = 1;
    lte_scan_session_keep_answer(&app.lte.scan, s);
    check_int("a new answer replaces it",
              row(1)->nr.sib24.count, 1);
}

/* The view was entered with a receiver that would not take LTE's rate. */
static void test_a_scan_at_another_rate(void) {
    begin(NULL, 0);
    app.applied.sample_rate_hz = 2000000;
    check_int("refused", lte_scan_begin(&app, 20, LTE_SCAN_FOR_OPERATORS,
                                        clock_now), -1);
    check_true("saying so", strstr(app.lte.scan.problem, "1.92") != NULL);
    check_int("and not running", lte_scan_session_running(&app.lte.scan), 0);
}

static void test_a_settle_starts_when_the_tuner_is_there(void) {
    uint32_t first;
    int i;

    begin(NULL, 0);
    a_move_takes = 0.1;
    lte_scan_begin(&app, 20, LTE_SCAN_FOR_OPERATORS, clock_now);
    check_close("the first channel", app.lte.scan.step_started, clock_now,
                1e-9);
    first = app.applied.frequency_hz;
    for (i = 0; i < 200 && app.applied.frequency_hz == first; i++) {
        clock_now += 0.068;
        update_lte_scan(&app, clock_now, 1);
    }
    check_close("and the next", app.lte.scan.step_started, clock_now, 1e-9);
    check_true("is another", app.applied.frequency_hz != first);
    a_move_takes = 0.0;
}

int main(void) {
    test_a_settle_starts_when_the_tuner_is_there();
    test_a_scan_at_another_rate();
    test_each_cell_is_asked();
    test_why_there_is_no_answer();
    test_no_blocks();
    test_held_still();
    test_a_tuning_refused();
    test_a_scan_takes_the_charts_with_the_cell();
    test_a_whole_scan();
    test_an_answer_after_the_scan();
    return check_report("an LTE band scan moving the receiver");
}
