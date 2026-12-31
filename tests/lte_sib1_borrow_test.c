#define _POSIX_C_SOURCE 200809L

#include "check.h"

#include "runtime/app.h"
#include "runtime/runtime.h"

/*
 * Where the receiver is left. The session says what it wants and has a suite
 * of its own; this asks that every way out of a borrowed rate ends at the
 * narrow one, on the carrier somebody chose.
 */

#define NARROW 1920000u
#define WIDE 15360000u
#define CARRIER 806000000u
#define HOME 100000000u

static struct app app;
static int refuse, retunes, recording, answer;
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
    retunes++;
    if (refuse)
        return -1;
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

int lte_rate_factor(int prb) { (void)prb; return 8; }

int lte_sib1_find(const struct lte_sib1_samples *in,
                  const struct lte_control_config *cfg,
                  const struct lte_sib1_others *others,
                  double frequency_offset_hz, struct lte_sib1_work *work,
                  struct lte_sib1_combine *combine,
                  struct lte_sib1_block *out) {
    (void)cfg; (void)others; (void)frequency_offset_hz; (void)work; (void)combine;
    memset(out, 0, sizeof(*out));
    return in->rate == WIDE ? answer : -1;
}

int lte_sib1_parse(const uint8_t *bits, int count,
                   struct lte_sib1_message *out) {
    (void)bits; (void)count;
    memset(out, 0, sizeof(*out));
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

/* The view on its carrier, having borrowed the receiver from HOME, and a cell
   whose broadcast has just been believed. */
static void begin(void) {
    struct lte_cell cell;
    struct lte_mib mib;

    memset(&app, 0, sizeof(app));
    receiver_lease_reset(&app.lease);
    refuse = retunes = recording = answer = 0;
    clock_now = 50.0;
    app.receiver_mode = 1;
    app.device.rate_max_hz = 61440000;
    app.applied.frequency_hz = HOME;
    app.applied.sample_rate_hz = 2000000;
    receiver_borrow(&app, &app.lte.lease_token);
    app.applied.frequency_hz = CARRIER;
    app.applied.sample_rate_hz = NARROW;
    memset(&cell, 0, sizeof(cell));
    memset(&mib, 0, sizeof(mib));
    cell.pci = 7;
    mib.bandwidth_prb = 50;
    lte_sib1_session_observe(&app.lte.sib1, CARRIER, &cell, &mib);
}

static int step_after(double seconds) {
    clock_now += seconds;
    return lte_sib1_step(&app);
}

static void narrow_on(const char *what, uint32_t frequency) {
    check_int(what, (long)app.applied.sample_rate_hz, NARROW);
    check_int("on the carrier", (long)app.applied.frequency_hz,
              (long)frequency);
    check_int("nothing borrowed", app.lte.sib1.borrowed, 0);
    check_int("only the view's claim left", receiver_lease_depth(&app.lease),
              1);
}

static void test_a_read(void) {
    begin();
    check_int("widening settles nothing", step_after(0), 0);
    check_int("wide", (long)app.applied.sample_rate_hz, WIDE);
    answer = 1;
    check_int("read, with no list to go on with", step_after(0.1),
              LTE_SETTLED_SIB1 | LTE_SETTLED_NR);
    narrow_on("back after a read", CARRIER);
    check_int("two retunes", retunes, 2);
    check_int("and it stays there", step_after(1), 0);
    check_int("without another", retunes, 2);
    receiver_return(&app, &app.lte.lease_token);
    check_int("the view can still go home", (long)app.applied.frequency_hz,
              HOME);
}

static void test_no_read(void) {
    begin();
    step_after(0);
    check_int("time runs out",
              step_after(LTE_SIB1_LIMIT_SECONDS), 1);
    narrow_on("back after the limit", CARRIER);

    begin();
    refuse = 1;
    check_int("a refusal is an outcome", step_after(0), 1);
    narrow_on("still narrow", CARRIER);
    refuse = 0;
    step_after(0);
    check_int("and is not tried again", retunes, 1);
}

/* The rate stays wide for SIB2 and goes back when it has come. */
static void test_it_stays_for_5g(void) {
    begin();
    listed.read = 1;
    listed.window = 10;
    si_schedule_add(&listed, 2, 0, 1, 80, 0);
    step_after(0);
    answer = 1;
    check_int("SIB1", step_after(0.1), LTE_SETTLED_SIB1);
    check_int("still wide", (long)app.applied.sample_rate_hz, WIDE);
    si_arrives = 1;
    check_int("SIB2", step_after(0.1), LTE_SETTLED_NR);
    check_int("given back", (long)app.applied.sample_rate_hz, NARROW);
    memset(&listed, 0, sizeof(listed));
    si_arrives = 0;
}

static void test_somebody_else_wants_it(void) {
    begin();
    step_after(0);
    lte_sib1_give_back(&app);
    narrow_on("given back on request", CARRIER);
    check_int("the question stands",
              (int)lte_sib1_session_current(&app.lte.sib1)->outcome,
              LTE_SIB1_WAITING);

    begin();
    step_after(0);
    retune_receiver(&app, CARRIER + 5000000, 0.0);
    step_after(0);
    narrow_on("a new tuning loses the rate and not the place",
              CARRIER + 5000000);

    begin();
    step_after(0);
    retune_receiver(&app, CARRIER + 20000, 0.0);
    lte_sib1_give_back(&app);
    narrow_on("however small the move", CARRIER + 20000);
}

/* Leaving the view, with a receiver that refuses once. No block asks again
   after that, and the view's own claim has to be reachable. */
static void test_leaving_after_a_refusal(void) {
    begin();
    step_after(0);
    refuse = 1;
    check_int("refused", lte_sib1_give_back(&app), -1);
    lte_sib1_let_go(&app);
    refuse = 0;
    check_int("the view returns", receiver_return(&app, &app.lte.lease_token),
              0);
    check_int("to the operator's rate", (long)app.applied.sample_rate_hz,
              2000000);
    check_int("and place", (long)app.applied.frequency_hz, HOME);
    check_int("nothing claimed", receiver_lease_depth(&app.lease), 0);
}

static void test_a_return_that_fails(void) {
    begin();
    step_after(0);
    answer = 1;
    refuse = 1;
    step_after(0);
    check_int("still held", app.lte.sib1.borrowed, 1);
    refuse = 0;
    step_after(0);
    narrow_on("and returned by the next block", CARRIER);
}

static void test_it_waits_its_turn(void) {
    begin();
    recording = 1;
    step_after(0);
    check_int("a recording is not cut short", retunes, 0);
    recording = 0;
    app.cal.drift_phase = DRIFT_MEASURE;
    step_after(0);
    check_int("nor the drift check", retunes, 0);
    app.cal.drift_phase = DRIFT_IDLE;
    step_after(0);
    check_int("then it goes", (long)app.applied.sample_rate_hz, WIDE);
}

int main(void) {
    test_a_read();
    test_it_stays_for_5g();
    test_no_read();
    test_somebody_else_wants_it();
    test_leaving_after_a_refusal();
    test_a_return_that_fails();
    test_it_waits_its_turn();
    return check_report("LTE SIB1: the borrowed rate always goes back");
}
