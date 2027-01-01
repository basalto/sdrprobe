#define _POSIX_C_SOURCE 200809L

#include "check.h"

#include "runtime/app.h"
#include "runtime/block_loop.h"
#include "runtime/runtime.h"

#include <time.h>
#include <unistd.h>

/*
 * The loop under every scripted run, over a source that is a script itself:
 * one letter a turn. 'b' a block, '-' none, 'E' the end with a block, 'e' the
 * end with none, 'F' and 'f' the same for a failure.
 */

static struct app app;
static const char *source;
static int taken, processed, slept, stop_after, spectrum;
static double clock_now;

int consume_latest(struct acquisition *acq, struct slot_snapshot *snapshot) {
    char turn = source[taken];

    (void)acq;
    memset(snapshot, 0, sizeof(*snapshot));
    /* The last one holds for ever, as a worker that has finished does. */
    if (source[taken + 1])
        taken++;
    else if (turn == 'E' || turn == 'F')
        source = turn == 'E' ? "e" : "f", taken = 0;
    snapshot->worker_done = strchr("EeFf", turn) != NULL;
    snapshot->worker_failed = strchr("Ff", turn) != NULL;
    if (snapshot->worker_failed)
        snprintf(snapshot->worker_error, sizeof(snapshot->worker_error),
                 "unplugged");
    return strchr("bEF", turn) != NULL;
}

int process_block(struct app *a, double now, int fft_size) {
    (void)a; (void)now; (void)fft_size;
    processed++;
    return spectrum;
}

int scope_requested_fft_size(const struct app *a) { (void)a; return 2048; }
double monotonic_seconds(void) { return clock_now; }

/* Linked ahead of the C library's. */
int nanosleep(const struct timespec *wanted, struct timespec *left) {
    (void)wanted; (void)left;
    slept++;
    return 0;
}

struct steps {
    int turns, blocks, spectra, ended;
    int done_at;            /* the turn that says so, or 0 */
    int again;              /* turns that ask for another at once */
};

int stop_requested(void) { return stop_after && stop_after-- == 1; }

static enum block_next step(struct app *a, const struct block_turn *turn,
                            void *run) {
    struct steps *s = run;

    (void)a;
    s->turns++;
    s->blocks += turn->have_new;
    s->spectra += turn->have_spectrum;
    s->ended += turn->ended;
    if (s->turns == s->done_at)
        return BLOCK_DONE;
    return s->turns <= s->again ? BLOCK_AGAIN : BLOCK_WAIT;
}

static enum block_loop_end drive(const char *script, int process,
                                 struct steps *s) {
    enum block_loop_end end;
    int said;

    source = script;
    taken = processed = slept = 0;
    spectrum = 1;
    app.receiver_error[0] = '\0';
    /* What it says of a failure is not this suite's output. */
    fflush(stderr);
    said = dup(STDERR_FILENO);
    if (!freopen("/dev/null", "w", stderr))
        return BLOCK_LOOP_STOPPED;
    end = block_loop(&app, process, step, s);
    fflush(stderr);
    dup2(said, STDERR_FILENO);
    close(said);
    return end;
}

static void test_it_goes_on_until_the_step_is_done(void) {
    struct steps s = { .done_at = 4 };

    check_int("done", drive("bb-b-", 1, &s), BLOCK_LOOP_DONE);
    check_int("four turns", s.turns, 4);
    check_int("three with a block", s.blocks, 3);
    check_int("each processed", processed, 3);
    check_int("to a spectrum", s.spectra, 3);
    check_int("it waits only when nothing came", slept, 1);
}

static void test_a_run_may_leave_the_processing_out(void) {
    struct steps s = { .done_at = 3 };

    check_int("done", drive("bbb", 0, &s), BLOCK_LOOP_DONE);
    check_int("nothing processed", processed, 0);
    check_int("the blocks are still said", s.blocks, 3);
    check_int("and no spectrum is", s.spectra, 0);
}

static void test_a_step_with_more_to_do_is_not_kept_waiting(void) {
    struct steps s = { .again = 5, .done_at = 6 };

    check_int("done", drive("-", 1, &s), BLOCK_LOOP_DONE);
    check_int("no waiting", slept, 0);
}

static void test_the_last_block_is_used(void) {
    struct steps s = { 0 };

    check_int("a capture ends", drive("bE", 1, &s), BLOCK_LOOP_ENDED);
    check_int("with its last block stepped", s.blocks, 2);
    check_int("and told it was", s.ended, 1);

    memset(&s, 0, sizeof(s));
    check_int("or after it", drive("be", 1, &s), BLOCK_LOOP_ENDED);
    check_int("with a turn to finish in", s.turns, 2);

    memset(&s, 0, sizeof(s));
    check_int("a source fails", drive("bF", 1, &s), BLOCK_LOOP_FAILED);
    check_int("with its last block stepped", s.blocks, 2);
}

/* The 5G scan: the ring still holds looks when the capture is over. */
static void test_the_end_waits_for_work_in_hand(void) {
    struct steps s = { .again = 4 };

    check_int("ended", drive("e", 1, &s), BLOCK_LOOP_ENDED);
    check_int("once it had no more to do", s.turns, 5);
}

static void test_a_failure_is_the_answer(void) {
    struct steps s = { .done_at = 1 };

    check_int("whatever the step says", drive("F", 1, &s), BLOCK_LOOP_FAILED);
    check_str("and why is kept", app.receiver_error, "unplugged");
    memset(&s, 0, sizeof(s));
    check_int("with no block", drive("f", 1, &s), BLOCK_LOOP_FAILED);
    check_int("there is nothing to step", s.turns, 0);
}

static void test_ctrl_c(void) {
    struct steps s = { 0 };

    stop_after = 3;
    check_int("stopped", drive("bbbb", 1, &s), BLOCK_LOOP_STOPPED);
    check_int("before the third", s.turns, 2);
    stop_after = 0;
}

int main(void) {
    test_it_goes_on_until_the_step_is_done();
    test_a_run_may_leave_the_processing_out();
    test_a_step_with_more_to_do_is_not_kept_waiting();
    test_the_last_block_is_used();
    test_the_end_waits_for_work_in_hand();
    test_a_failure_is_the_answer();
    test_ctrl_c();
    return check_report("the loop under every scripted run");
}
