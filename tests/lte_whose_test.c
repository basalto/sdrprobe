#define _POSIX_C_SOURCE 200809L

#include "check.h"

#include "runtime/app.h"
#include "runtime/runtime.h"

/*
 * The LTE band scan against made-up carriers, and above all its last pass:
 * which cells are asked, what each entry says afterwards, and that the receiver
 * is back at the narrow rate before the next one.
 */

#define NARROW 1920000u
#define WIDE 15360000u

/* What is on the air at one frequency. */
struct carrier {
    uint32_t hz;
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
static int si_arrives;

double monotonic_seconds(void) { return clock_now; }

void debug_log_write(const char *keyword, const char *fmt, ...) {
    (void)keyword;
    (void)fmt;
}

int retune_receiver_at_rate(struct app *a, uint32_t frequency, uint32_t rate,
                            double ppm) {
    (void)ppm;
    if (frequency == refuse_at)
        return -1;
    if (rate == WIDE) {
        if (refuse_wide)
            return -1;
        retunes_wide++;
    }
    if (a->applied.frequency_hz != frequency)
        looks_here = 0;
    a->applied.frequency_hz = frequency;
    a->applied.sample_rate_hz = rate;
    return 0;
}

int retune_receiver(struct app *a, uint32_t frequency, double ppm) {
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

int lte_si_clock_set(struct lte_si_clock *clock,
                     const struct lte_sib1_samples *in,
                     const struct lte_sib1_block *block) {
    (void)in; (void)block;
    return clock->set = 1;
}

void lte_si_clock_follow(struct lte_si_clock *clock,
                         const struct lte_sib1_samples *in) {
    (void)clock; (void)in;
}

/* SIB2 is the only one that comes. */
int lte_si_find(const struct lte_sib1_samples *in,
                const struct lte_control_config *cfg,
                const struct lte_sib1_others *others,
                double frequency_offset_hz, struct lte_si_clock *clock,
                const uint8_t wanted[LTE_SI_SUBFRAMES],
                struct lte_sib1_work *work, struct lte_si_found *found) {
    (void)in; (void)cfg; (void)others; (void)frequency_offset_hz; (void)clock;
    (void)wanted; (void)work;
    memset(found, 0, sizeof(*found));
    found->count = si_arrives;
    return si_arrives;
}

int lte_si_parse(const uint8_t *bits, int count, struct lte_si_message *out) {
    (void)bits; (void)count;
    memset(out, 0, sizeof(*out));
    out->has_sib2 = 1;
    return 1;
}

const char *lte_si_state_name(enum lte_si_state state) {
    (void)state;
    return "";
}

/* A band of thirty channels, 100 kHz apart from 796 MHz. */
static const struct lte_band BAND = { .band = 20, .earfcn_low = 6200,
                                      .earfcn_high = 6229 };

int lte_bands_reachable(double lower_hz, double upper_hz, int *out, int max) {
    (void)lower_hz; (void)upper_hz; (void)max;
    out[0] = 20;
    return 1;
}

const struct lte_band *lte_band_for_number(int number) {
    return number == 20 ? &BAND : NULL;
}

int lte_earfcn_downlink_hz(unsigned int earfcn, uint32_t *frequency_hz) {
    *frequency_hz = 796000000u + (earfcn - 6200) * 100000u;
    return 1;
}

/* update_lte()'s own, of which only whether it feeds the session is asked. */
static int fed, picked_pci;
int lte_earfcn_for_hz(double hz) { (void)hz; return 0; }
int lte_rate_multiple(double rate) { return (int)(rate / NARROW); }
size_t lte_narrow_add(struct lte_narrow_run *run,
                      const struct lte_sib1_samples *in) {
    (void)run; (void)in;
    return 0;
}
void lte_session_pick(struct lte_session *s, uint32_t carrier_hz, int pci) {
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
    int i;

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
    app.lte.scan.running = 1;
    for (i = 0; i < count; i++) {
        app.lte.scan.found[i].frequency_hz = carriers[i].hz;
        app.lte.scan.found[i].pci = carriers[i].pci;
    }
    app.lte.scan.found_count = count;
}

/* The whole pass, a block every 68 ms or none at all. The seconds it took. */
static double run(int have_block) {
    double began = clock_now;
    int steps = 0;

    if (lte_whose_begin(&app, clock_now) < 0)
        return -1.0;
    do {
        clock_now += 0.068;
    } while (!lte_whose_step(&app, clock_now, have_block) && ++steps < 5000);
    check_true("the pass ends", steps < 5000);
    check_int("not asking any more", app.lte.scan.asking_whose, 0);
    check_int("at the narrow rate", (long)app.applied.sample_rate_hz, NARROW);
    check_int("nothing claimed", receiver_lease_depth(&app.lease), 0);
    return clock_now - began;
}

static int whose(int i) { return (int)app.lte.scan.found[i].whose; }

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
        check_int("its own answer", app.lte.scan.found[i].sib1.tracking_area,
                  band[i].pci);
        check_int("and its broadcast has read", app.lte.scan.found[i].read, 1);
    }
    check_int("one excursion a cell", retunes_wide, 3);
    check_int("no search at the wide rate", looked_while_wide, 0);
    check_int("each read knowing of the cell beside it", others_told, 3);
    check_msg(took < 3.0, "three cells took %.1f s", took);
}

static void test_why_there_is_no_answer(void) {
    static const struct carrier band[] = {
        { 796000000, 1, 99, 1, 0, 1 },      /* never found again */
        { 806000000, 2, 1, 0, 0, 1 },
        { 816000000, 3, 1, 1, 0, 0 },
        { 826000000, 4, 1, 1, 1, 1 },
        { 836000000, 5, 1, 1, 0, 1 },
    };
    double took;

    begin(band, 5);
    took = run(1);
    check_int("not found again", whose(0), LTE_WHOSE_NO_BROADCAST);
    check_int("no broadcast", whose(1), LTE_WHOSE_NO_BROADCAST);
    check_int("no message in time", whose(2), LTE_WHOSE_UNREAD);
    check_int("an extended prefix", whose(3), LTE_WHOSE_UNREAD);
    check_int("and the one after them is still read", whose(4),
              LTE_WHOSE_READ);
    check_msg(took < 5 * (LTE_SCAN_SETTLE_SECONDS + LTE_SCAN_WHOSE_SECONDS),
              "took %.1f s", took);

    begin(band + 4, 1);
    app.device.rate_max_hz = 3200000;
    run(1);
    check_int("out of reach", whose(0), LTE_WHOSE_OUT_OF_REACH);

    begin(band + 4, 1);
    refuse_wide = 1;
    run(1);
    check_int("refused", whose(0), LTE_WHOSE_REFUSED);

    /* A recording is not cut short for this, so the question is never put. */
    begin(band + 4, 1);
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
    lte_whose_begin(&app, clock_now);
    while (app.applied.sample_rate_hz == NARROW && clock_now < 60.0) {
        clock_now += 0.068;
        lte_whose_step(&app, clock_now, 1);
    }
    check_int("reading", (long)app.applied.sample_rate_hz, WIDE);
    for (steps = 0; !lte_whose_step(&app, clock_now, 0) && steps < 5000;
         steps++)
        clock_now += 0.068;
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
        lte_whose_begin(&app, clock_now);
        for (steps = 0; steps < 200 && (wide
                 ? app.applied.sample_rate_hz == NARROW
                 : app.lte.scan.looks.taken < 2); steps++) {
            clock_now += 0.068;
            lte_whose_step(&app, clock_now, 1);
        }
        check_true("under way", steps < 200);
        lte_sib1_give_back(&app);
        retune_receiver(&app, 950000000, 0.0);
        clock_now += 20.0;
        for (steps = 0; steps < 200 && !lte_whose_step(&app, clock_now, 1);
             steps++)
            clock_now += 0.068;
        check_int("and still read", whose(0), LTE_WHOSE_READ);
    }
}

static void test_a_tuning_refused(void) {
    static const struct carrier band[] = {
        { 796000000, 1, 1, 1, 0, 1 },
        { 806000000, 2, 1, 1, 0, 1 },
        { 816000000, 3, 1, 1, 0, 1 },
    };

    begin(band, 3);
    refuse_at = band[1].hz;
    run(1);
    check_int("the one before", whose(0), LTE_WHOSE_READ);
    check_int("the one refused", whose(1), LTE_WHOSE_REFUSED);
    check_int("and the one after", whose(2), LTE_WHOSE_READ);

    begin(band, 1);
    refuse_at = band[0].hz;
    check_int("nobody left to ask", lte_whose_begin(&app, 0.0), -1);
    check_int("and it says why", whose(0), LTE_WHOSE_REFUSED);
}

/* Steps of a whole scan until it is over, or has borrowed the wide rate. */
static void scan_until(int wide) {
    int steps;

    for (steps = 0; steps < 5000 && app.lte.scan.running &&
                    !(wide && app.applied.sample_rate_hz == WIDE); steps++) {
        clock_now += 0.068;
        update_lte_scan(&app, clock_now, 1);
    }
    check_true("the scan gets there", steps < 5000);
}

static void test_a_whole_scan(void) {
    static const struct carrier band[] = {
        { 796000000, 28, 1, 1, 0, 1 },
        { 798000000, 59, 1, 1, 0, 1 },
    };
    struct lte_band_scan *scan = &app.lte.scan;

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
    check_int("not asking", scan->asking_whose, 0);
    check_int("the cells stay", scan->found_count, 2);
    check_int("in order", scan->found[0].pci, 59);
    check_int("and were not asked", whose(1), LTE_WHOSE_UNASKED);

    begin(band, 2);
    app.applied.frequency_hz = 100000000;
    app.applied.sample_rate_hz = 2000000;
    enter_lte(&app);
    lte_scan_begin(&app, 20, LTE_SCAN_FOR_OPERATORS, clock_now);
    scan_until(1);
    leave_lte(&app);
    check_int("leaving goes home", (long)app.applied.frequency_hz, 100000000);
    check_int("at the operator's rate", (long)app.applied.sample_rate_hz,
              2000000);
    check_int("with nothing running", scan->running || scan->asking_whose, 0);
}

/* PCI 59 and 158 at 2640 MHz: two cells on one carrier, and the scan listed
   whichever it happened to read. */
static void test_both_cells_of_a_carrier(void) {
    static const struct carrier band[] = {
        { 796000000, 28, 1, 1, 0, 1 },
        { 798000000, 59, 9, 1, 0, 1 },
    };
    static const struct carrier shadow[] = { { 796000000, 28, 1, 0, 0, 1 } };
    struct lte_band_scan *scan = &app.lte.scan;
    int i, on_first = 0, on_second = 0, read = 0;

    begin(band, 2);
    lte_scan_begin(&app, 20, LTE_SCAN_FOR_OPERATORS, clock_now);
    scan_until(0);
    check_int("two on each", scan->found_count, 4);
    for (i = 0; i < scan->found_count; i++) {
        int first = scan->found[i].frequency_hz == band[0].hz;

        on_first += first && (scan->found[i].pci == 28 ||
                              scan->found[i].pci == 500);
        on_second += !first && (scan->found[i].pci == 59 ||
                                scan->found[i].pci == 500);
        read += scan->found[i].whose == LTE_WHOSE_READ;
    }
    check_int("both of the first", on_first, 2);
    check_int("and the one that comes late", on_second, 2);
    check_int("each asked for itself", read, 4);

    begin(band, 1);
    neighbour_reads = 0;
    lte_scan_begin(&app, 20, LTE_SCAN_FOR_OPERATORS, clock_now);
    scan_until(0);
    check_int("one that never reads is not listed", scan->found_count, 1);
    check_int("beside the one that does", scan->found[0].pci, 28);

    begin(band, 1);
    neighbour_reads = 1;
    lte_scan_begin(&app, 20, LTE_SCAN_FOR_OPERATORS, clock_now);
    scan_until(0);
    check_int("nor one that reads once", scan->found_count, 1);

    /* A shadow: it repeats, never reads, and the real cell reads late. */
    begin(shadow, 1);
    neighbour_from = 7;
    lte_scan_begin(&app, 20, LTE_SCAN_FOR_OPERATORS, clock_now);
    scan_until(0);
    check_int("one that never reads gives way", scan->found_count, 1);
    check_int("to the one that does", scan->found[0].pci, 500);

    begin(band, 1);
    lte_scan_begin(&app, 20, LTE_SCAN_FOR_OPERATORS, clock_now);
    for (i = 0; i < 20000 && !(scan->confirming && scan->looks.taken == 1);
         i++) {
        clock_now += 0.068;
        update_lte_scan(&app, clock_now, 1);
    }
    check_true("under way", i < 20000);
    retune_receiver(&app, 950000000, 0.0);
    clock_now += 10.0;
    update_lte_scan(&app, clock_now, 0);
    scan_until(0);
    check_int("held still, both are still found", scan->found_count, 2);

    begin(band, 1);
    lte_scan_begin(&app, 20, LTE_SCAN_FOR_CARRIERS, clock_now);
    scan_until(0);
    check_int("and a scan for carriers wants one of each", scan->found_count,
              1);
}

static void test_nothing_to_ask(void) {
    begin(NULL, 0);
    check_int("an empty list has no pass", lte_whose_begin(&app, 0.0), -1);
    check_int("and none is under way", app.lte.scan.asking_whose, 0);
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
    lte_whose_keep_answer(&app);
    check_int("nothing new", whose(1), LTE_WHOSE_UNREAD);
    s->cells[s->current].outcome = LTE_SIB1_ANSWERED;
    s->cells[s->current].message.tracking_area = 7;
    lte_whose_keep_answer(&app);
    check_int("listed", whose(1), LTE_WHOSE_READ);
    check_int("with what it said", app.lte.scan.found[1].sib1.tracking_area,
              7);
    check_int("and not on another carrier", whose(0), LTE_WHOSE_UNREAD);
}

/* The receiver is on a GSM channel for the moment of a drift re-check, and the
   session forgets the picked cell on another carrier. */
static void test_a_drift_check_is_not_a_carrier(void) {
    begin(NULL, 0);
    app.applied.sample_rate_hz = NARROW;
    fed = 0;
    app.cal.drift_phase = DRIFT_MEASURE;
    update_lte(&app, clock_now);
    check_int("nothing is fed while it runs", fed, 0);
    app.cal.drift_phase = DRIFT_IDLE;
    update_lte(&app, clock_now);
    check_int("and it is after", fed, 1);
}

/* The pass waits for the 5G part of a cell too, and its limit ends that. */
static void test_what_it_says_about_5g(void) {
    static const struct carrier band[] = {
        { 796000000, 1, 1, 1, 0, 1 },
        { 806000000, 2, 1, 1, 0, 1 },
    };
    const struct lte_found_cell *found = app.lte.scan.found;
    double took;

    listed.read = 1;
    listed.window = 10;
    si_schedule_add(&listed, 2, 0, 1, 80, 0);
    si_arrives = 1;
    begin(band, 2);
    run(1);
    check_int("whose", whose(0), LTE_WHOSE_READ);
    check_int("and 5G", found[0].nr.offer, LTE_SI_READ);
    check_int("no frequencies listed", found[0].nr.frequencies, LTE_SI_ABSENT);
    check_int("the next as well", found[1].nr.offer, LTE_SI_READ);

    si_schedule_add(&listed, 24, 0, 2, 640, 0);
    begin(band, 2);
    took = run(1);
    check_int("still whose", whose(1), LTE_WHOSE_READ);
    check_int("SIB2", found[1].nr.offer, LTE_SI_READ);
    check_int("SIB24 was missed", found[1].nr.frequencies, LTE_SI_MISSED);
    check_msg(took < 2 * (LTE_SCAN_SETTLE_SECONDS + LTE_SCAN_WHOSE_SECONDS),
              "took %.1f s", took);
    memset(&listed, 0, sizeof(listed));
    si_arrives = 0;
}

int main(void) {
    test_what_it_says_about_5g();
    test_a_drift_check_is_not_a_carrier();
    test_each_cell_is_asked();
    test_why_there_is_no_answer();
    test_no_blocks();
    test_held_still();
    test_a_tuning_refused();
    test_nothing_to_ask();
    test_a_whole_scan();
    test_both_cells_of_a_carrier();
    test_an_answer_after_the_scan();
    return check_report("an LTE band scan, and whose each cell it found is");
}
