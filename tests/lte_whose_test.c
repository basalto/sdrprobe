#define _POSIX_C_SOURCE 200809L

#include "check.h"

#include "runtime/app.h"
#include "runtime/runtime.h"

/*
 * The scan's last pass, against a band of made-up carriers: which cells are
 * asked, what each entry says afterwards, and that the receiver is back at the
 * narrow rate before the next one.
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
static int looked_while_wide;
static double clock_now;

double monotonic_seconds(void) { return clock_now; }

void debug_log_write(const char *keyword, const char *fmt, ...) {
    (void)keyword;
    (void)fmt;
}

int retune_receiver_at_rate(struct app *a, uint32_t frequency, uint32_t rate,
                            double ppm) {
    (void)ppm;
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

/* A neighbour first and then the cell: only the one listed is asked. */
int lte_cell_search_all(const float *i_samples, const float *q_samples,
                        size_t count, double sample_rate, float full_scale,
                        struct lte_cell *cells, int max_cells,
                        struct lte_trace *trace) {
    const struct carrier *c = here();

    (void)i_samples; (void)q_samples; (void)count; (void)full_scale;
    (void)max_cells; (void)trace;
    looked_while_wide |= sample_rate != NARROW;
    looks_here++;
    memset(cells, 0, 2 * sizeof(*cells));
    cells[0].pci = 500;
    if (!c || looks_here < c->appears_at)
        return 1;
    cells[1].pci = c->pci;
    cells[1].extended_cp = c->extended;
    return 2;
}

int lte_broadcast_read(const float *i_samples, const float *q_samples,
                       size_t count, double sample_rate,
                       const struct lte_cell *cell, struct lte_mib *out,
                       int *copies, struct lte_trace *trace) {
    const struct carrier *c = here();

    (void)i_samples; (void)q_samples; (void)count; (void)sample_rate;
    (void)copies; (void)trace;
    memset(out, 0, sizeof(*out));
    out->bandwidth_prb = 50;
    return cell->pci == 500 || (c && c->broadcast);
}

int lte_rate_factor(int prb) { (void)prb; return 8; }

int lte_sib1_find(const struct lte_sib1_samples *in,
                  const struct lte_control_config *cfg,
                  double frequency_offset_hz, struct lte_sib1_work *work,
                  struct lte_sib1_combine *combine,
                  struct lte_sib1_block *out) {
    const struct carrier *c = here();

    (void)cfg; (void)frequency_offset_hz; (void)work; (void)combine;
    memset(out, 0, sizeof(*out));
    return in->rate == WIDE ? c && c->message : -1;
}

/* The tracking area says which cell answered. */
int lte_sib1_parse(const uint8_t *bits, int count,
                   struct lte_sib1_message *out) {
    (void)bits; (void)count;
    memset(out, 0, sizeof(*out));
    out->tracking_area = here()->pci;
    return 1;
}

static void begin(const struct carrier *carriers, int count) {
    int i;

    memset(&app, 0, sizeof(app));
    receiver_lease_reset(&app.lease);
    air = carriers;
    air_count = count;
    refuse_wide = recording = retunes_wide = looked_while_wide = 0;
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
    clock_now += LTE_SCAN_WHOSE_SECONDS;
    check_int("given up", lte_whose_step(&app, clock_now, 0), 1);
    check_int("and the rate is back", (long)app.applied.sample_rate_hz,
              NARROW);
    check_int("as a read that failed", whose(0), LTE_WHOSE_UNREAD);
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
    lte_whose_note(&app);
    check_int("nothing new", whose(1), LTE_WHOSE_UNREAD);
    s->cells[s->current].outcome = LTE_SIB1_ANSWERED;
    s->cells[s->current].message.tracking_area = 7;
    lte_whose_note(&app);
    check_int("listed", whose(1), LTE_WHOSE_READ);
    check_int("with what it said", app.lte.scan.found[1].sib1.tracking_area,
              7);
    check_int("and not on another carrier", whose(0), LTE_WHOSE_UNREAD);
}

int main(void) {
    test_each_cell_is_asked();
    test_why_there_is_no_answer();
    test_no_blocks();
    test_nothing_to_ask();
    test_an_answer_after_the_scan();
    return check_report("the LTE scan's last pass: whose each cell is");
}
