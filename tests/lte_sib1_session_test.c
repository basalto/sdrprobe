#include "check.h"

#include "tech/lte_sib1_session.h"

/*
 * When SIB1 is looked for, at what rate, whose it is and what is said when it
 * is not there. The finder and the reader are stand-ins: they have suites of
 * their own, and what is asked here is which blocks reach them and with what
 * cell.
 */

#define NARROW 1920000u
#define WIDE 15360000u
#define CARRIER 806000000u

static struct lte_control_config asked_cell;
static double asked_offset;
static int asked, answer, parses;
static struct si_schedule listed;           /* what SIB1 lists */
static enum lte_sib1_status answer_status;

int lte_rate_factor(int prb) { return prb == 50 ? 8 : prb == 6 ? 1 : 16; }

static int pile_found;             /* copies there when asked */
static double asked_seconds;
static int others_seen, other_seen;    /* how many others, and the first */

int lte_sib1_find(const struct lte_sib1_samples *in,
                  const struct lte_control_config *cfg,
                  const struct lte_sib1_others *others,
                  double frequency_offset_hz, struct lte_sib1_work *work,
                  struct lte_sib1_combine *combine,
                  struct lte_sib1_block *out) {
    (void)work;
    others_seen = others->count;
    other_seen = others->count ? others->cell[0].pci : -1;
    asked++;
    asked_seconds = in->started_at;
    pile_found = combine->copies++;
    asked_cell = *cfg;
    asked_offset = frequency_offset_hz;
    memset(out, 0, sizeof(*out));
    out->status = answer_status;
    out->copies = combine->copies;
    return answer;
}

int lte_sib1_parse(const uint8_t *bits, int count,
                   struct lte_sib1_message *out) {
    (void)bits; (void)count;
    memset(out, 0, sizeof(*out));
    out->band = 20;
    out->schedule = listed;
    return parses;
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

/* The other messages: which subframes are asked for, and what comes. */
static struct lte_si_message says;
static int looked, arrives, wanted_count;

int lte_si_find(const struct lte_sib1_samples *in,
                const struct lte_control_config *cfg,
                const struct lte_sib1_others *others,
                double frequency_offset_hz, struct lte_si_clock *clock,
                const uint8_t wanted[LTE_SI_SUBFRAMES],
                struct lte_sib1_work *work, struct lte_si_found *found) {
    int n;

    (void)in; (void)cfg; (void)others; (void)frequency_offset_hz; (void)clock;
    (void)work;
    memset(found, 0, sizeof(*found));
    looked++;
    for (n = wanted_count = 0; n < LTE_SI_SUBFRAMES; n++)
        wanted_count += wanted[n];
    found->tried = 1;
    found->count = arrives;
    return arrives;
}

int lte_si_parse(const uint8_t *bits, int count, struct lte_si_message *out) {
    (void)bits; (void)count;
    *out = says;
    return 1;
}

static void set_answer(int result, enum lte_sib1_status status, int parse) {
    asked = 0;
    answer = result;
    answer_status = status;
    parses = parse;
}

/* One block of the narrow chain: a cell, and its broadcast when prb is not 0. */
static void observe_at(struct lte_sib1_session *s, uint32_t hz, int pci,
                       double offset, int prb) {
    struct lte_cell cell;
    struct lte_mib mib;

    memset(&cell, 0, sizeof(cell));
    memset(&mib, 0, sizeof(mib));
    cell.pci = pci;
    cell.frequency_offset_hz = offset;
    mib.bandwidth_prb = prb;
    mib.antenna_ports = 2;
    mib.phich_resource_sixths = 6;
    mib.phich_extended = 1;
    lte_sib1_session_observe(s, hz, &cell, prb ? &mib : NULL);
}
static void observe(struct lte_sib1_session *s, int pci, double offset,
                    int prb) {
    observe_at(s, CARRIER, pci, offset, prb);
}

/* A block of 0.1 s, which is what it adds to a clock of signal tried. */
static int feed(struct lte_sib1_session *s, double now) {
    struct lte_sib1_samples in = {NULL, NULL, WIDE / 10, WIDE, 0.0, 0};
    in.started_at = now;
    return lte_sib1_session_feed(s, &in, now, NULL);
}
static int outcome(const struct lte_sib1_session *s) {
    const struct lte_sib1_cell *c = lte_sib1_session_current(s);
    return c ? (int)c->outcome : -1;
}
static const char *said(const struct lte_sib1_session *s) {
    static char text[160];
    lte_sib1_session_status(s, text, sizeof(text));
    return text;
}

static void test_narrow_widen_read_give_back(void) {
    struct lte_sib1_session s;

    lte_sib1_session_reset(&s);
    set_answer(1, LTE_SIB1_READ, 1);
    check_int("nothing found, nothing wanted",
              (long)lte_sib1_session_wants(&s, NARROW, 61440000), 0);
    observe(&s, 7, 100.0, 0);
    check_int("a cell alone does not say how wide it is",
              (long)lte_sib1_session_wants(&s, NARROW, 61440000), 0);
    check_int("nor is it tried", feed(&s, 0.0), 0);
    check_int("at all", asked, 0);
    observe(&s, 7, 200.0, 50);
    check_int("its broadcast does",
              (long)lte_sib1_session_wants(&s, NARROW, 61440000), WIDE);
    check_int("not over before it began", lte_sib1_session_done(&s), 0);
    check_str("nor pretends to be under way", said(&s),
              "SIB1 has not been read yet.");
    lte_sib1_session_borrowed(&s, 10.0);
    check_int("one borrowing at a time",
              (long)lte_sib1_session_wants(&s, NARROW, 61440000), 0);
    check_str("and it says why nothing moves", said(&s),
              "Reading SIB1 at 15.36 MS/s; the measurements are paused.");
    check_int("read", feed(&s, 10.5), 1);
    check_int("this cell", asked_cell.pci, 7);
    check_int("its width", asked_cell.prb, 50);
    check_int("its ports", asked_cell.ports, 2);
    check_int("its acknowledgement channel", asked_cell.phich_sixths, 6);
    check_int("and where that is", asked_cell.phich_extended, 1);
    check_close("its offset", asked_offset, 200.0, 0.0);
    check_int("over", lte_sib1_session_done(&s), 1);
    lte_sib1_session_returned(&s);
    check_int("given back", lte_sib1_session_done(&s), 0);
    check_int("answered", outcome(&s), LTE_SIB1_ANSWERED);
    check_close("in", lte_sib1_session_current(&s)->seconds, 0.5, 1e-9);
    check_str("nothing to explain", said(&s), "");
    observe(&s, 7, 0.0, 50);
    check_int("the next broadcast asks for nothing",
              (long)lte_sib1_session_wants(&s, NARROW, 61440000), 0);
}

static void test_two_cells_on_one_carrier(void) {
    struct lte_sib1_session s;

    lte_sib1_session_reset(&s);
    set_answer(1, LTE_SIB1_READ, 1);
    observe(&s, 7, 0.0, 50);
    feed(&s, 0.0);
    observe(&s, 8, 0.0, 0);
    check_true("the first cell's answer is not the second's",
               lte_sib1_session_current(&s) == NULL);
    observe(&s, 8, 0.0, 50);
    check_int("which is wanted for itself", outcome(&s), LTE_SIB1_WAITING);
    check_int("and read", feed(&s, 0.0), 1);
    check_int("as itself", asked_cell.pci, 8);
    check_int("knowing of one other", others_seen, 1);
    check_int("which is the first", other_seen, 7);
    /* The search goes back and forth between them for as long as it runs. */
    observe(&s, 7, 0.0, 0);
    check_int("back to the first, still answered", outcome(&s),
              LTE_SIB1_ANSWERED);
    check_int("nothing to borrow for",
              (long)lte_sib1_session_wants(&s, NARROW, 61440000), 0);
    observe(&s, 8, 0.0, 50);
    check_int("nor for the second",
              (long)lte_sib1_session_wants(&s, NARROW, 61440000), 0);
    check_int("two reads in all", asked, 2);
}

/* A block that holds several: the strongest is always the first of them, and
   would be the only one ever asked. */
static void test_every_cell_gets_its_turn(void) {
    struct lte_sib1_session s;
    struct lte_cell one, two;
    struct lte_mib mib;
    struct lte_sib1_sighting seen[2] = { { &one, &mib }, { &two, &mib } };

    memset(&one, 0, sizeof(one));
    memset(&two, 0, sizeof(two));
    memset(&mib, 0, sizeof(mib));
    one.pci = 7;
    two.pci = 8;
    mib.bandwidth_prb = 50;
    mib.antenna_ports = 2;
    lte_sib1_session_reset(&s);
    lte_sib1_session_observe_all(&s, CARRIER, seen, 2);
    check_int("the first is asked first",
              lte_sib1_session_current(&s)->cell.pci, 7);
    set_answer(1, LTE_SIB1_READ, 1);
    check_int("and answers", feed(&s, 0.0), 1);
    seen[1].mib = NULL;
    lte_sib1_session_observe_all(&s, CARRIER, seen, 2);
    check_int("one nobody has believed is not asked",
              lte_sib1_session_current(&s)->cell.pci, 7);
    seen[1].mib = &mib;
    lte_sib1_session_observe_all(&s, CARRIER, seen, 2);
    check_int("then the other", lte_sib1_session_current(&s)->cell.pci, 8);
    set_answer(0, LTE_SIB1_NO_MESSAGE, 1);
    feed(&s, 0.0);
    lte_sib1_session_observe_all(&s, CARRIER, seen, 2);
    feed(&s, 0.1);
    check_int("whose copies go on adding up past the first", pile_found, 1);
    set_answer(1, LTE_SIB1_READ, 1);
    check_int("answers too", feed(&s, 0.0), 1);
    lte_sib1_session_observe_all(&s, CARRIER, seen, 2);
    check_int("and the first is the one shown",
              lte_sib1_session_current(&s)->cell.pci, 7);
    check_int("with its answer kept", outcome(&s), LTE_SIB1_ANSWERED);
}

/* A cell known only so that it can be taken out. */
static void test_one_known_beside_it(void) {
    struct lte_sib1_session s;
    struct lte_cell cell;
    struct lte_mib mib;

    memset(&cell, 0, sizeof(cell));
    memset(&mib, 0, sizeof(mib));
    cell.pci = 8;
    mib.bandwidth_prb = 100;
    mib.antenna_ports = 2;
    lte_sib1_session_reset(&s);
    observe(&s, 7, 100.0, 50);
    lte_sib1_session_know(&s, CARRIER + 5000000, &cell, &mib);
    check_true("not from another carrier",
               lte_sib1_session_cell(&s, 8) == NULL);
    lte_sib1_session_know(&s, CARRIER, &cell, &mib);
    lte_sib1_session_know(&s, CARRIER, &cell, &mib);
    check_int("once", s.count, 2);
    check_int("the current one stays", lte_sib1_session_current(&s)->cell.pci,
              7);
    check_int("and its frequency", (long)s.frequency_offset_hz, 100);
    check_int("the other is known by its width",
              lte_sib1_session_cell(&s, 8)->cell.prb, 100);
    check_int("and nobody has asked it", lte_sib1_session_cell(&s, 8)->outcome,
              LTE_SIB1_WAITING);
}

static void test_another_carrier_forgets(void) {
    struct lte_sib1_session s;

    lte_sib1_session_reset(&s);
    set_answer(1, LTE_SIB1_READ, 1);
    observe(&s, 7, 0.0, 50);
    feed(&s, 0.0);
    observe_at(&s, CARRIER + 2, 7, 0.0, 0);
    check_int("a hertz or two of read-back is the same carrier", outcome(&s),
              LTE_SIB1_ANSWERED);
    observe_at(&s, CARRIER + 5000000, 7, 0.0, 0);
    check_int("the same identity elsewhere is another cell", outcome(&s), -1);
}

static void test_the_ways_of_not_answering(void) {
    struct lte_sib1_session s;

    lte_sib1_session_reset(&s);
    observe(&s, 7, 0.0, 50);
    check_int("an RTL-SDR cannot",
              (long)lte_sib1_session_wants(&s, NARROW, 3200000), 0);
    check_int("which is an answer", outcome(&s), LTE_SIB1_OUT_OF_REACH);
    check_str("with its numbers", said(&s), "SIB1 needs 15.36 MS/s to hear "
              "this whole cell; this source reaches 3.20.");

    lte_sib1_session_again(&s);
    check_int("asked again, on another receiver",
              (long)lte_sib1_session_wants(&s, NARROW, 61440000), WIDE);
    lte_sib1_session_refused(&s);
    check_str("which would not move", said(&s), "The receiver would not move "
              "to 15.36 MS/s to read SIB1.");
    check_int("and is not asked twice",
              (long)lte_sib1_session_wants(&s, NARROW, 61440000), 0);

    lte_sib1_session_again(&s);
    set_answer(0, LTE_SIB1_NO_MESSAGE, 1);
    lte_sib1_session_borrowed(&s, 100.0);
    feed(&s, 100.1);
    answer_status = LTE_SIB1_BAD_PARITY;
    feed(&s, 100.0 + LTE_SIB1_LIMIT_SECONDS - 0.01);
    check_int("still inside the limit", lte_sib1_session_done(&s), 0);
    feed(&s, 100.0 + LTE_SIB1_LIMIT_SECONDS);
    check_int("and at it", lte_sib1_session_done(&s), 1);
    check_int("timed out", outcome(&s), LTE_SIB1_TIMED_OUT);
    check_str("with its numbers", said(&s),
              "No SIB1 passed its CRC in 4.0 s and 3 blocks.");
    check_int("bad blocks counted",
              (long)lte_sib1_session_current(&s)->parity_failures, 2);
    lte_sib1_session_returned(&s);
    observe(&s, 7, 0.0, 50);
    check_int("a failure does not retry by itself",
              (long)lte_sib1_session_wants(&s, NARROW, 61440000), 0);
    lte_sib1_session_again(&s);
    check_int("a request does",
              (long)lte_sib1_session_wants(&s, NARROW, 61440000), WIDE);
}

static void test_a_source_already_wide_enough(void) {
    struct lte_sib1_session s;

    lte_sib1_session_reset(&s);
    observe(&s, 7, 0.0, 6);
    check_int("a six-block cell needs nothing more",
              (long)lte_sib1_session_wants(&s, NARROW, 3200000), 0);
    check_int("and is not out of reach", outcome(&s), LTE_SIB1_WAITING);
    observe(&s, 8, 0.0, 50);
    check_int("nor does a wide capture",
              (long)lte_sib1_session_wants(&s, WIDE, WIDE), 0);
    set_answer(0, LTE_SIB1_NO_MESSAGE, 1);
    feed(&s, 1000.0);
    check_int("with nothing borrowed the time of day is no limit",
              outcome(&s), LTE_SIB1_WAITING);
    set_answer(-1, LTE_SIB1_NO_SUBFRAME, 1);
    feed(&s, 0.0);
    check_int("a rate that does not cover the cell is not a try",
              (long)lte_sib1_session_current(&s)->blocks_tried, 1);
    set_answer(1, LTE_SIB1_READ, 0);
    check_int("nor is another message an answer", feed(&s, 0.0), 0);
}

/* Copies are of one cell's message; another's on the same pile are noise. */
static void test_whose_copies_they_are(void) {
    struct lte_sib1_session s;

    lte_sib1_session_reset(&s);
    set_answer(0, LTE_SIB1_BAD_PARITY, 1);
    observe(&s, 7, 0.0, 50);
    feed(&s, 0.1);
    observe(&s, 7, 0.0, 50);
    feed(&s, 0.2);
    check_int("the same cell's add up", pile_found, 1);
    observe(&s, 8, 0.0, 50);
    feed(&s, 0.3);
    check_int("another's start again", pile_found, 0);
    observe(&s, 7, 0.0, 50);
    feed(&s, 0.4);
    check_int("and so does the first, come back to", pile_found, 0);
    observe(&s, 7, 0.0, 25);
    feed(&s, 0.5);
    check_int("and a cell that turns out another width", pile_found, 0);
    feed(&s, 0.6);
    lte_sib1_session_borrowed(&s, 1.0);
    feed(&s, 1.1);
    check_int("a new borrowing starts again", pile_found, 0);
    lte_sib1_session_returned(&s);
    lte_sib1_session_again(&s);
    feed(&s, 1.2);
    check_int("and so does asking again", pile_found, 0);
    set_answer(1, LTE_SIB1_READ, 1);
    feed(&s, 1.3);
    check_close("placed by when its first sample was on air", asked_seconds,
                1.3, 1e-9);
    check_int("and how many it took is kept",
              lte_sib1_session_current(&s)->copies, 2);
}

/* The limit is looked at when a block is tried, and a stream that stopped
   brings none. */
static void test_a_stream_that_stopped(void) {
    struct lte_sib1_session s;
    double late = 10.0 + LTE_SIB1_LIMIT_SECONDS + LTE_SIB1_GRACE_SECONDS;

    lte_sib1_session_reset(&s);
    observe(&s, 7, 0.0, 50);
    check_int("nothing borrowed is never late",
              lte_sib1_session_overdue(&s, 1e6), 0);
    lte_sib1_session_borrowed(&s, 10.0);
    check_int("nor is a read inside its limit",
              lte_sib1_session_overdue(&s, late - 0.1), 0);
    check_int("which goes on", outcome(&s), LTE_SIB1_WAITING);
    check_int("past it, it is", lte_sib1_session_overdue(&s, late), 1);
    check_int("and timed out", outcome(&s), LTE_SIB1_TIMED_OUT);
    check_int("the rate goes back", lte_sib1_session_done(&s), 1);
    check_int("refused, it is not asked at every turn",
              lte_sib1_session_overdue(&s, late + 0.1), 0);
    check_int("and is asked again", lte_sib1_session_overdue(
                  &s, late + LTE_SIB1_GRACE_SECONDS), 1);
    lte_sib1_session_returned(&s);
    check_int("until it has gone", lte_sib1_session_overdue(&s, 1e6), 0);
}

/* A recording is read at any speed, so its limit is the signal in it. */
static void test_a_limit_with_nothing_borrowed(void) {
    struct lte_sib1_session s;
    int n;

    lte_sib1_session_reset(&s);
    observe(&s, 8, 0.0, 50);
    set_answer(0, LTE_SIB1_NO_MESSAGE, 1);
    for (n = 0; n < LTE_SIB1_LIMIT_SECONDS / 0.1 - 1; n++)
        feed(&s, 0.0);
    check_int("still trying", outcome(&s), LTE_SIB1_WAITING);
    feed(&s, 0.0);
    feed(&s, 0.0);
    check_int("then it says so", outcome(&s), LTE_SIB1_TIMED_OUT);
    check_int("with nothing to give back", lte_sib1_session_done(&s), 0);
    lte_sib1_session_again(&s);
    check_int("and can be asked again", outcome(&s), LTE_SIB1_WAITING);
}

static void test_an_extended_prefix(void) {
    struct lte_sib1_session s;
    struct lte_cell cell;

    lte_sib1_session_reset(&s);
    memset(&cell, 0, sizeof(cell));
    cell.extended_cp = 1;
    lte_sib1_session_observe(&s, CARRIER, &cell, NULL);
    check_str("said why there is nothing", said(&s),
              "SIB1 is not read from a cell with the extended cyclic prefix.");
    cell.extended_cp = 0;
    cell.pci = 1;
    lte_sib1_session_observe(&s, CARRIER, &cell, NULL);
    check_str("and not of the next cell", said(&s), "");
}

static void test_every_outcome_has_a_word(void) {
    check_str("read", lte_sib1_outcome_name(LTE_SIB1_ANSWERED), "read");
    check_str("reach", lte_sib1_outcome_name(LTE_SIB1_OUT_OF_REACH),
              "out-of-reach");
    check_str("refused", lte_sib1_outcome_name(LTE_SIB1_REFUSED), "refused");
    check_str("time", lte_sib1_outcome_name(LTE_SIB1_TIMED_OUT), "timed-out");
}

static void test_more_cells_than_it_keeps(void) {
    struct lte_sib1_session s;
    int pci;

    lte_sib1_session_reset(&s);
    set_answer(1, LTE_SIB1_READ, 1);
    for (pci = 0; pci <= LTE_SIB1_CELLS; pci++) {
        observe(&s, pci, 0.0, 50);
        feed(&s, 0.0);
    }
    check_int("the newest", lte_sib1_session_current(&s)->cell.pci,
              LTE_SIB1_CELLS);
    observe(&s, 1, 0.0, 0);
    check_int("the second oldest is kept", outcome(&s), LTE_SIB1_ANSWERED);
    observe(&s, 0, 0.0, 0);
    check_int("the oldest is not", outcome(&s), -1);
}

/* SIB2 in message 1 and SIB24 in message 2, ten subframes each. */
static void list_both(void) {
    memset(&listed, 0, sizeof(listed));
    memset(&says, 0, sizeof(says));
    listed.read = 1;
    listed.window = 10;
    listed.messages = 2;
    si_schedule_add(&listed, 2, 0, 1, 80, 0);
    si_schedule_add(&listed, 24, 0, 2, 640, 0);
    looked = arrives = 0;
}
static const struct lte_says_nr *nr_of(const struct lte_sib1_session *s) {
    return &lte_sib1_session_current(s)->nr;
}

static void test_what_it_says_about_5g(void) {
    struct lte_sib1_session s;

    lte_sib1_session_reset(&s);
    list_both();
    set_answer(1, LTE_SIB1_READ, 1);
    observe(&s, 7, 0.0, 50);
    lte_sib1_session_borrowed(&s, 0.0);
    check_int("SIB1 is an answer at once", feed(&s, 0.1), 1);
    check_int("the same samples are looked in", looked, 1);
    check_int("ten subframes for each, without SIB1's own", wanted_count, 19);
    check_int("the rate stays", lte_sib1_session_done(&s), 0);
    check_str("and it says why", said(&s), "Reading what it says about 5G at "
              "15.36 MS/s; the measurements are paused.");
    arrives = 1;
    says.has_sib2 = 1;
    says.sib2.count = 1;
    says.sib2.nr_offered[0] = 1;
    check_int("no second answer", feed(&s, 0.2), 0);
    check_int("SIB1 is not looked for again", asked, 1);
    check_int("SIB2 is read", nr_of(&s)->offer_state, LTE_SI_READ);
    check_int("and kept", nr_of(&s)->sib2.nr_offered[0], 1);
    check_int("not over", lte_sib1_session_done(&s), 0);
    says.has_sib2 = 0;
    says.has_sib24 = 1;
    says.sib24.count = 3;
    feed(&s, 0.3);
    check_int("only the other is asked for", wanted_count, 10);
    check_int("read", nr_of(&s)->list_state, LTE_SI_READ);
    check_int("three of them", nr_of(&s)->sib24.count, 3);
    check_int("over", lte_sib1_session_done(&s), 1);
    lte_sib1_session_returned(&s);
    check_int("not asked again",
              (long)lte_sib1_session_wants(&s, NARROW, 61440000), 0);
    memset(&listed, 0, sizeof(listed));
}

static void test_5g_that_does_not_come(void) {
    struct lte_sib1_session s;

    lte_sib1_session_reset(&s);
    list_both();
    set_answer(1, LTE_SIB1_READ, 1);
    observe(&s, 7, 0.0, 50);
    lte_sib1_session_borrowed(&s, 0.0);
    feed(&s, 0.1);
    feed(&s, LTE_SIB1_LIMIT_SECONDS);
    check_int("one limit for all of it", lte_sib1_session_done(&s), 1);
    check_int("SIB1 stands", outcome(&s), LTE_SIB1_ANSWERED);
    check_int("SIB2 was missed", nr_of(&s)->offer_state, LTE_SI_MISSED);
    check_int("and SIB24", nr_of(&s)->list_state, LTE_SI_MISSED);

    lte_sib1_session_returned(&s);
    lte_sib1_session_again(&s);
    check_int("asked again it starts over", nr_of(&s)->offer_state,
              LTE_SI_UNASKED);
    lte_sib1_session_borrowed(&s, 10.0);
    feed(&s, 10.1);
    check_int("a stream that stopped", lte_sib1_session_overdue(&s, 20.0), 1);
    check_int("ends it as well", nr_of(&s)->list_state, LTE_SI_MISSED);

    lte_sib1_session_returned(&s);
    lte_sib1_session_again(&s);
    feed(&s, 0.0);
    lte_sib1_session_refused(&s);
    check_int("a receiver that will not move", nr_of(&s)->offer_state,
              LTE_SI_MISSED);
    check_int("does not take SIB1 back", outcome(&s), LTE_SIB1_ANSWERED);
    memset(&listed, 0, sizeof(listed));
}

static void test_what_the_list_leaves_out(void) {
    struct lte_sib1_session s;

    list_both();
    listed.count = 1;
    lte_sib1_session_reset(&s);
    set_answer(1, LTE_SIB1_READ, 1);
    observe(&s, 7, 0.0, 50);
    feed(&s, 0.1);
    check_int("no SIB24", nr_of(&s)->list_state, LTE_SI_ABSENT);
    check_int("SIB2 is asked for all the same", nr_of(&s)->offer_state,
              LTE_SI_READING);
    listed.more = 1;
    observe(&s, 8, 0.0, 50);
    feed(&s, 0.2);
    check_int("a list that goes on might have it", nr_of(&s)->list_state,
              LTE_SI_UNLISTED);
    memset(&listed, 0, sizeof(listed));
    observe(&s, 9, 0.0, 50);
    feed(&s, 0.3);
    check_int("no list, no SIB2", nr_of(&s)->offer_state, LTE_SI_UNLISTED);
    check_int("nothing more is open",
              lte_sib1_cell_open(lte_sib1_session_current(&s)), 0);
}

/* Two cells taking turns each keep their own place in the eight frames, until
   the rate they are counted at changes. */
static void test_each_cell_has_its_clock(void) {
    struct lte_sib1_session s;

    lte_sib1_session_reset(&s);
    list_both();
    set_answer(1, LTE_SIB1_READ, 1);
    observe(&s, 7, 0.0, 50);
    feed(&s, 0.1);
    observe(&s, 8, 0.0, 50);
    feed(&s, 0.2);
    observe(&s, 7, 0.0, 50);
    looked = asked = 0;
    feed(&s, 0.3);
    check_int("come back to, it goes on", looked, 1);
    check_int("without SIB1", asked, 0);
    lte_sib1_session_borrowed(&s, 1.0);
    check_int("another rate starts again", s.cells[0].clock.set, 0);
    check_int("for both", s.cells[1].clock.set, 0);
    memset(&listed, 0, sizeof(listed));
}

int main(void) {
    test_what_it_says_about_5g();
    test_5g_that_does_not_come();
    test_what_the_list_leaves_out();
    test_each_cell_has_its_clock();
    test_narrow_widen_read_give_back();
    test_two_cells_on_one_carrier();
    test_every_cell_gets_its_turn();
    test_one_known_beside_it();
    test_another_carrier_forgets();
    test_the_ways_of_not_answering();
    test_a_source_already_wide_enough();
    test_whose_copies_they_are();
    test_a_stream_that_stopped();
    test_a_limit_with_nothing_borrowed();
    test_an_extended_prefix();
    test_every_outcome_has_a_word();
    test_more_cells_than_it_keeps();
    return check_report("LTE SIB1: when to widen, when to stop, whose it is");
}
