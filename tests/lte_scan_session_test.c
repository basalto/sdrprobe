#include "check.h"
#include "lte_si_stub.h"

#include "tech/lte_scan_session.h"

/*
 * The LTE band scan's sequence against made-up carriers, with no receiver: a
 * tuning is a number this file keeps, and refusing one is an answer it gives.
 */

#define NARROW 1920000u
#define WIDE 15360000u
#define BLOCK_SECONDS 0.068
#define SAMPLE_PAIRS LTE_REMAINDER_PAIRS

/* What is on the air at one frequency. */
struct carrier {
    uint32_t hz;
    int pci;
    int appears_at;         /* the first look that finds it */
    int broadcast;          /* its broadcast reads */
    int extended;
    int message;            /* and its SIB1 */
};

/* A band of thirty channels, 100 kHz apart from 796 MHz. */
static const struct lte_band BAND = { .band = 20, .earfcn_low = 6200,
                                      .earfcn_high = 6229 };

static struct lte_scan_session scan;
static struct lte_sib1_session sib1;
static struct lte_remainder room;
static const struct carrier *air;
static int air_count, looks_here;
static uint32_t tuned_hz, rate_hz;
static double clock_now;
static int refuse_wide, asked_back, finished, confirmed, tunings;
static uint32_t refuse_at;
static enum lte_scan_phase refuse_in;
static int neighbour, neighbour_from, neighbour_reads;
static struct si_schedule listed;

static const struct carrier *here(void) {
    int i;

    for (i = 0; i < air_count; i++)
        if (air[i].hz == tuned_hz)
            return &air[i];
    return NULL;
}

int lte_earfcn_downlink_hz(unsigned int earfcn, uint32_t *frequency_hz) {
    *frequency_hz = 796000000u + (earfcn - 6200) * 100000u;
    return 1;
}

static int broadcast_reads(int pci) {
    const struct carrier *c = here();

    if (pci == 500)
        return looks_here >= neighbour_from && looks_here <= neighbour_reads;
    return c && c->broadcast;
}

/* The cell when it is there, and with `neighbour` another on every carrier. */
int lte_cells_read(const float *i_samples, const float *q_samples,
                   size_t count, double sample_rate, float full_scale,
                   struct lte_remainder *under,
                   struct lte_cell_read out[LTE_CELLS_READ_MAX]) {
    const struct carrier *c = here();
    int found = 0, i;

    (void)i_samples; (void)q_samples; (void)count; (void)full_scale;
    (void)under;
    check_true("never searched at the wide rate", sample_rate == NARROW);
    looks_here++;
    if (!c)
        return 0;
    memset(out, 0, 2 * sizeof(*out));
    if (looks_here >= c->appears_at) {
        out[found].cell.pci = c->pci;
        out[found].cell.extended_cp = c->extended;
        out[found++].cell.pss_correlation = c->pci / 100.0f;
    }
    if (neighbour)
        out[found++].cell.pci = 500;
    for (i = 0; i < found; i++) {
        out[i].mib.bandwidth_prb = 50;
        out[i].read = broadcast_reads(out[i].cell.pci);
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

    (void)cfg; (void)others; (void)frequency_offset_hz; (void)work;
    (void)combine;
    memset(out, 0, sizeof(*out));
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

/* Do what an event asks for, as a receiver would. */
static void obey(struct lte_scan_event *event, int have_block) {
    int asked = !!event->retune_hz + event->give_back + event->read_sib1;
    struct lte_sib1_samples in;

    check_true("one thing at a time", asked <= 1);
    confirmed += event->confirmed;
    while (event->retune_hz) {
        uint32_t hz = event->retune_hz;

        check_int("never while the rate is borrowed", (long)rate_hz, NARROW);
        tunings++;
        if (hz == refuse_at && scan.phase == refuse_in) {
            lte_scan_session_refused(&scan, "no lock", event);
            continue;
        }
        if (hz != tuned_hz)
            looks_here = 0;
        tuned_hz = hz;
        lte_scan_session_tuned(&scan, &sib1, clock_now);
        break;
    }
    finished += event->finished;
    if (event->give_back) {
        asked_back++;
        rate_hz = NARROW;
        lte_sib1_session_returned(&sib1);
    }
    if (!event->read_sib1)
        return;
    if (have_block) {
        memset(&in, 0, sizeof(in));
        in.count = SAMPLE_PAIRS;
        in.rate = rate_hz;
        lte_sib1_session_feed(&sib1, &in, clock_now, NULL);
    }
    if (lte_sib1_session_done(&sib1) ||
        lte_sib1_session_overdue(&sib1, clock_now)) {
        rate_hz = NARROW;
        lte_sib1_session_returned(&sib1);
    }
    if (have_block && lte_sib1_session_wants(&sib1, rate_hz, 61440000)) {
        if (refuse_wide) {
            lte_sib1_session_refused(&sib1);
        } else {
            rate_hz = WIDE;
            lte_sib1_session_borrowed(&sib1, clock_now);
        }
    }
}

static void step(int have_block) {
    struct lte_scan_block block = { NULL, NULL, SAMPLE_PAIRS, 0.0, 1.0f, 0,
                                    &room };
    struct lte_scan_event event;

    clock_now += BLOCK_SECONDS;
    block.sample_rate = rate_hz;
    block.centre_hz = tuned_hz;
    lte_scan_session_tick(&scan, have_block ? &block : NULL, &sib1, clock_now,
                          &event);
    obey(&event, have_block);
}

static void begin(const struct carrier *carriers, int count,
                  enum lte_scan_purpose purpose) {
    struct lte_scan_event event;

    air = carriers;
    air_count = count;
    clock_now = 50.0;
    rate_hz = NARROW;
    tuned_hz = looks_here = 0;
    asked_back = finished = confirmed = tunings = 0;
    lte_sib1_session_reset(&sib1);
    lte_scan_session_begin(&scan, &BAND, purpose, clock_now, &event);
    obey(&event, 0);
}

/* The air is as it was for a test that says nothing of it. */
static void plain(void) {
    refuse_wide = neighbour = neighbour_from = 0;
    neighbour_reads = 1000;
    refuse_at = 0;
}

/* On until it is in `phase`, or over. */
static void until(enum lte_scan_phase phase, int have_block) {
    int steps;

    for (steps = 0; steps < 5000 && scan.phase != phase &&
                    lte_scan_session_running(&scan); steps++)
        step(have_block);
    check_int("gets there", scan.phase, phase);
}

/* The cells found, and from then on the air as `then` has it. */
static double ask_whose(const struct carrier *then, int count) {
    static struct carrier easy[LTE_SCAN_MAX_FOUND];
    double began;
    int i;

    for (i = 0; i < count; i++) {
        easy[i] = then[i];
        easy[i].appears_at = easy[i].broadcast = 1;
        easy[i].extended = 0;
    }
    begin(easy, count, LTE_SCAN_FOR_OPERATORS);
    until(LTE_SCAN_WHOSE, 1);
    check_int("all of them listed", scan.found_count, count);
    check_int("the pass before it is over", confirmed, 1);
    air = then;
    looks_here = 0;
    began = clock_now;
    until(LTE_SCAN_IDLE, 1);
    check_int("over by itself", finished, 1);
    check_int("with the rate back", (long)rate_hz, NARROW);
    check_str("and nothing wrong", scan.problem, "");
    return clock_now - began;
}

static const struct lte_found_cell *cell_at(uint32_t hz) {
    static const struct lte_found_cell none = { .whose = (enum lte_whose)99 };
    int i;

    for (i = 0; i < scan.found_count; i++)
        if (scan.found[i].frequency_hz == hz)
            return &scan.found[i];
    return &none;
}

static void test_the_band_is_walked(void) {
    static const struct carrier band[] = {
        { 796000000, 28, 1, 1, 0, 1 },
        { 798300000, 59, 1, 1, 0, 1 },
    };

    plain();
    begin(band, 0, LTE_SCAN_FOR_OPERATORS);
    check_int("begins at the first channel", (long)tuned_hz, 796000000);
    check_int("sweeping", scan.phase, LTE_SCAN_SWEEP);
    until(LTE_SCAN_IDLE, 1);
    check_int("every channel once", tunings, 30);
    check_int("and counted", scan.candidate, 30);
    check_int("nothing on any", scan.found_count, 0);
    check_int("over by itself", finished, 1);
    check_int("no list, no second look", confirmed, 0);

    begin(band, 2, LTE_SCAN_FOR_CARRIERS);
    until(LTE_SCAN_IDLE, 1);
    check_int("both", scan.found_count, 2);
    check_int("the stronger first", scan.found[0].pci, 59);
    check_int("asked again", confirmed, 1);
    check_int("but not whose", scan.found[0].whose, LTE_WHOSE_UNASKED);

    begin(band, 2, LTE_SCAN_FOR_CARRIERS);
    check_int("a new scan forgets them", scan.found_count, 0);

    /* No stream at all still ends, each channel after its own wait. */
    until(LTE_SCAN_IDLE, 0);
    check_int("with no blocks nothing is found", scan.found_count, 0);
}

static void test_why_there_is_no_answer(void) {
    static const struct carrier band[] = {
        { 796000000, 1, 999, 1, 0, 1 },     /* never found again */
        { 797400000, 2, 1, 0, 0, 1 },
        { 798800000, 3, 1, 1, 0, 0 },
    };
    static const struct carrier more[] = {
        { 796000000, 4, 1, 1, 1, 1 },
        { 797400000, 5, 1, 1, 0, 1 },
    };
    double took;

    plain();
    took = ask_whose(band, 3);
    check_int("not found again", cell_at(796000000)->whose,
              LTE_WHOSE_NO_BROADCAST);
    check_int("no broadcast", cell_at(797400000)->whose,
              LTE_WHOSE_NO_BROADCAST);
    check_int("no message in time", cell_at(798800000)->whose,
              LTE_WHOSE_UNREAD);
    check_msg(took < 3 * (LTE_SCAN_SETTLE_SECONDS + LTE_SCAN_WHOSE_SECONDS),
              "took %.1f s", took);

    ask_whose(more, 2);
    check_int("an extended prefix", cell_at(796000000)->whose,
              LTE_WHOSE_UNREAD);
    check_int("and the other is still read", cell_at(797400000)->whose,
              LTE_WHOSE_READ);
    check_int("its own answer", cell_at(797400000)->sib1.tracking_area, 5);

    plain();
    refuse_wide = 1;
    ask_whose(more + 1, 1);
    check_int("the wider rate refused", cell_at(797400000)->whose,
              LTE_WHOSE_REFUSED);
}

/* A stream that stops, before a cell is found and in the middle of a read. */
static void test_the_stream_stops(void) {
    static const struct carrier band[] = { { 796000000, 3, 1, 1, 0, 0 } };

    plain();
    begin(band, 1, LTE_SCAN_FOR_OPERATORS);
    until(LTE_SCAN_WHOSE, 1);
    until(LTE_SCAN_IDLE, 0);
    check_int("never asked", scan.found[0].whose, LTE_WHOSE_UNASKED);

    begin(band, 1, LTE_SCAN_FOR_OPERATORS);
    until(LTE_SCAN_WHOSE, 1);
    while (rate_hz == NARROW && lte_scan_session_running(&scan))
        step(1);
    check_int("reading", (long)rate_hz, WIDE);
    until(LTE_SCAN_IDLE, 0);
    check_int("the rate is back", (long)rate_hz, NARROW);
    check_int("as a read that failed", scan.found[0].whose, LTE_WHOSE_UNREAD);
}

/* Held still in any pass, the step it was on begins again. Each pass had this
   rule to itself once, and it was put right twice. */
static void test_held_still(void) {
    static const struct carrier band[] = { { 796000000, 3, 1, 1, 0, 1 } };
    static const enum lte_scan_phase phases[] = {
        LTE_SCAN_SWEEP, LTE_SCAN_CONFIRM, LTE_SCAN_WHOSE
    };
    size_t i;
    int wide;

    plain();
    for (i = 0; i < 3; i++)
        for (wide = 0; wide < (phases[i] == LTE_SCAN_WHOSE ? 2 : 1); wide++) {
            uint32_t place;
            int before;

            begin(band, 1, LTE_SCAN_FOR_OPERATORS);
            until(phases[i], 1);
            while (wide && rate_hz == NARROW)
                step(1);
            /* A cell that read at once would have the step over already. */
            air_count = wide;
            while (!wide && !scan.looks.taken)
                step(1);
            air_count = 1;
            before = tunings;
            place = tuned_hz;
            if (!wide)
                tuned_hz = 950000000;
            clock_now += 20.0;
            step(0);
            check_int("a borrowed rate goes back first", asked_back, wide);
            if (wide)
                step(0);
            check_int("tuned again", tunings, before + 1);
            check_int("to the same place", (long)tuned_hz, (long)place);
            check_int("and asked afresh", scan.looks.taken, 0);
            until(LTE_SCAN_IDLE, 1);
            check_int("still found", scan.found_count, 1);
            check_int("still read", scan.found[0].whose, LTE_WHOSE_READ);
        }
}

static void test_a_tuning_refused(void) {
    static const struct carrier band[] = {
        { 796000000, 3, 1, 1, 0, 1 },
        { 797400000, 2, 1, 1, 0, 1 },
        { 798800000, 1, 1, 1, 0, 1 },
    };

    plain();
    refuse_at = 796000000;
    refuse_in = LTE_SCAN_SWEEP;
    begin(band, 3, LTE_SCAN_FOR_OPERATORS);
    check_int("nothing began", scan.phase, LTE_SCAN_IDLE);
    check_str("and it says why", scan.problem,
              "The receiver would not tune to 796.0 MHz: no lock");

    refuse_at = 796500000;
    begin(band, 3, LTE_SCAN_FOR_OPERATORS);
    check_str("nothing wrong yet", scan.problem, "");
    until(LTE_SCAN_IDLE, 1);
    check_str("nor does the sweep end in silence", scan.problem,
              "The receiver would not tune to 796.5 MHz: no lock");
    check_int("it is not finished", finished, 0);
    check_int("what it had found stays", scan.found_count, 1);

    refuse_at = 797400000;
    refuse_in = LTE_SCAN_CONFIRM;
    begin(band, 3, LTE_SCAN_FOR_OPERATORS);
    until(LTE_SCAN_IDLE, 1);
    check_str("nor the confirmation", scan.problem,
              "The receiver would not tune to 797.4 MHz: no lock");
    check_int("not finished either", finished, 0);

    /* The last pass goes on to the others. */
    refuse_in = LTE_SCAN_WHOSE;
    begin(band, 3, LTE_SCAN_FOR_OPERATORS);
    until(LTE_SCAN_IDLE, 1);
    check_int("finished", finished, 1);
    check_str("with nothing wrong", scan.problem, "");
    check_int("the one before", cell_at(796000000)->whose, LTE_WHOSE_READ);
    check_int("the one refused", cell_at(797400000)->whose, LTE_WHOSE_REFUSED);
    check_int("and the one after", cell_at(798800000)->whose, LTE_WHOSE_READ);

    refuse_at = 796000000;
    begin(band, 1, LTE_SCAN_FOR_OPERATORS);
    until(LTE_SCAN_IDLE, 1);
    check_int("with nobody left it is over", finished, 1);
    check_int("and the row says why", scan.found[0].whose, LTE_WHOSE_REFUSED);

    plain();
    begin(band, 1, LTE_SCAN_FOR_OPERATORS);
    check_str("the next scan starts clean", scan.problem, "");
}

/* PCI 59 and 158 at 2640 MHz: two cells on one carrier, and the scan listed
   whichever it happened to read. */
static void test_both_cells_of_a_carrier(void) {
    static const struct carrier band[] = {
        { 796000000, 28, 1, 1, 0, 1 },
        { 798000000, 59, 9, 1, 0, 1 },
    };
    static const struct carrier shadow[] = { { 796000000, 28, 1, 0, 0, 1 } };
    int i, on_first = 0, on_second = 0, read = 0;

    plain();
    neighbour = 1;
    begin(band, 2, LTE_SCAN_FOR_OPERATORS);
    until(LTE_SCAN_IDLE, 1);
    check_int("two on each", scan.found_count, 4);
    for (i = 0; i < scan.found_count; i++) {
        int first = scan.found[i].frequency_hz == band[0].hz;

        on_first += first && (scan.found[i].pci == 28 ||
                              scan.found[i].pci == 500);
        on_second += !first && (scan.found[i].pci == 59 ||
                                scan.found[i].pci == 500);
        read += scan.found[i].whose == LTE_WHOSE_READ;
    }
    check_int("both of the first", on_first, 2);
    check_int("and the one that comes late", on_second, 2);
    check_int("each asked for itself", read, 4);

    neighbour_reads = 0;
    begin(band, 1, LTE_SCAN_FOR_OPERATORS);
    until(LTE_SCAN_IDLE, 1);
    check_int("one that never reads is not listed", scan.found_count, 1);
    check_int("beside the one that does", scan.found[0].pci, 28);

    neighbour_reads = 1;
    begin(band, 1, LTE_SCAN_FOR_OPERATORS);
    until(LTE_SCAN_IDLE, 1);
    check_int("nor one that reads once", scan.found_count, 1);

    /* A shadow: it repeats, never reads, and the real cell reads late. */
    neighbour_reads = 1000;
    neighbour_from = 7;
    begin(shadow, 1, LTE_SCAN_FOR_OPERATORS);
    until(LTE_SCAN_IDLE, 1);
    check_int("one that never reads gives way", scan.found_count, 1);
    check_int("to the one that does", scan.found[0].pci, 500);

    neighbour_from = 0;
    begin(band, 1, LTE_SCAN_FOR_CARRIERS);
    until(LTE_SCAN_IDLE, 1);
    check_int("and a scan for carriers wants one of each", scan.found_count,
              1);
}

/* An entry that does not come back loses its place. */
static void test_what_does_not_hold_up(void) {
    static const struct carrier band[] = { { 796000000, 28, 1, 0, 0, 0 } };

    plain();
    begin(band, 1, LTE_SCAN_FOR_OPERATORS);
    until(LTE_SCAN_CONFIRM, 1);
    air_count = 0;
    until(LTE_SCAN_IDLE, 1);
    check_int("dropped", scan.confirm_dropped, 1);
    check_int("none left", scan.found_count, 0);
    check_int("and that is a whole scan", finished, 1);
}

static void test_stopped(void) {
    static const struct carrier band[] = { { 796000000, 28, 1, 1, 0, 1 } };

    plain();
    begin(band, 1, LTE_SCAN_FOR_OPERATORS);
    until(LTE_SCAN_CONFIRM, 1);
    lte_scan_session_stop(&scan);
    check_int("not running", lte_scan_session_running(&scan), 0);
    check_int("the cell stays", scan.found_count, 1);
    check_str("nothing went wrong", scan.problem, "");
    step(1);
    check_int("and it stays stopped", scan.phase, LTE_SCAN_IDLE);
    lte_scan_session_clear(&scan);
    check_int("cleared", scan.found_count, 0);
    check_int("with no row picked", scan.selected, -1);
}

/* The pass waits for the 5G part of a cell too, and its limit ends that. */
static void test_what_it_says_about_5g(void) {
    static const struct carrier band[] = {
        { 796000000, 1, 1, 1, 0, 1 },
        { 798000000, 2, 1, 1, 0, 1 },
    };
    double took;

    plain();
    listed.read = 1;
    listed.window = 10;
    si_schedule_add(&listed, 2, 0, 1, 80, 0);
    si_arrives = 1;
    ask_whose(band, 2);
    check_int("whose", scan.found[0].whose, LTE_WHOSE_READ);
    check_int("and 5G", scan.found[0].nr.offer_state, LTE_SI_READ);
    check_int("no frequencies listed", scan.found[0].nr.list_state,
              LTE_SI_ABSENT);
    check_int("the next as well", scan.found[1].nr.offer_state, LTE_SI_READ);

    si_schedule_add(&listed, 24, 0, 2, 640, 0);
    took = ask_whose(band, 2);
    check_int("still whose", scan.found[1].whose, LTE_WHOSE_READ);
    check_int("SIB2", scan.found[1].nr.offer_state, LTE_SI_READ);
    check_int("SIB24 was missed", scan.found[1].nr.list_state, LTE_SI_MISSED);
    check_msg(took < 2 * (LTE_SCAN_SETTLE_SECONDS + LTE_SCAN_WHOSE_SECONDS),
              "took %.1f s", took);
    memset(&listed, 0, sizeof(listed));
    si_arrives = 0;
}

int main(void) {
    test_the_band_is_walked();
    test_what_does_not_hold_up();
    test_both_cells_of_a_carrier();
    test_why_there_is_no_answer();
    test_what_it_says_about_5g();
    test_the_stream_stops();
    test_held_still();
    test_a_tuning_refused();
    test_stopped();
    return check_report("an LTE band scan, pass by pass, with no receiver");
}
