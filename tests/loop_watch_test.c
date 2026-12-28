#include "check.h"

#include "server/loop_watch.h"

/* Whether the serve loop is said to be late, and what is blamed. */

#define BLOCK 0.0655

static struct loop_watch watch;
static char line[200];

static int pass(double advance, double publish, double link, int retuned,
                double now) {
    struct loop_pass p;

    memset(&p, 0, sizeof(p));
    p.seconds[LOOP_ADVANCE] = advance;
    p.seconds[LOOP_PUBLISH] = publish;
    p.seconds[LOOP_LINK] = link;
    p.block_seconds = BLOCK;
    p.had_block = 1;
    p.retuned = retuned;
    line[0] = '\0';
    return loop_watch_pass(&watch, &p, now, line, sizeof(line));
}

static void test_a_pass_that_keeps_up_says_nothing(void) {
    loop_watch_begin(&watch, "gsm");
    check_int("twenty milliseconds", pass(0.014, 0.005, 0.001, 0, 0.0), 0);
    check_int("nor exactly a block", pass(BLOCK, 0.0, 0.0, 0, 0.1), 0);
    check_int("none was slow", watch.slow, 0);
}

static void test_a_slow_one_is_said_with_its_parts(void) {
    loop_watch_begin(&watch, "survey");
    /* At 0.0 on the loop's own clock, which is a time and not "never". */
    check_int("said at once", pass(0.610, 0.004, 0.001, 0, 0.0), 1);
    check_true("where", strstr(line, "slow on survey") != NULL);
    check_true("how long", strstr(line, "615.0 ms against 65.5") != NULL);
    check_true("and in what", strstr(line, "block 610.0") != NULL);
    /* Each part within a block, and the pass not. */
    loop_watch_begin(&watch, "fm");
    check_int("the sum is what counts", pass(0.03, 0.03, 0.03, 0, 1.0), 1);
}

static void test_it_is_not_a_trace(void) {
    int i, said = 0;

    loop_watch_begin(&watch, "tetra");
    for (i = 0; i < 100; i++)
        said += pass(0.1, 0.0, 0.0, 0, 1.0 + i * 0.1);
    check_int("one line in ten seconds", said, 1);
    check_int("then another", pass(0.1, 0.0, 0.0, 0, 11.1), 1);
    check_true("which counts what it left out",
               strstr(line, "100 since last said") != NULL);
    check_int("and none is lost to the total", watch.slow, 101);
}

/* The receiver's time, which this program cannot spend less of. */
static void test_a_retune_is_not_slowness(void) {
    loop_watch_begin(&watch, "lte");
    check_int("not said", pass(0.180, 0.0, 0.0, 1, 0.0), 0);
    check_int("nor counted slow", watch.slow, 0);
    check_int("but counted", watch.retunes, 1);
    pass(0.010, 0.0, 0.0, 0, 0.1);
    check_close("nor in the worst", watch.worst, 0.010, 1e-9);
}

static void test_a_screen_is_summed_up(void) {
    loop_watch_begin(&watch, "srd");
    check_int("nothing seen, nothing said",
              loop_watch_summary(&watch, line, sizeof(line)), 0);
    pass(0.010, 0.010, 0.0, 0, 0.0);
    pass(0.010, 0.070, 0.0, 0, 0.1);
    check_int("otherwise a line",
              loop_watch_summary(&watch, line, sizeof(line)), 1);
    check_str("which is", line,
              "srd: 2 blocks, mean 50.0 ms, worst 80.0 (publish), 1 slow, "
              "0 retunes");
}

int main(void) {
    test_a_pass_that_keeps_up_says_nothing();
    test_a_slow_one_is_said_with_its_parts();
    test_it_is_not_a_trace();
    test_a_retune_is_not_slowness();
    test_a_screen_is_summed_up();
    return check_report("whether the serve loop keeps up, and what is slow");
}
