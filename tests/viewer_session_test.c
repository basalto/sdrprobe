#include "check.h"

#include "server/viewer_session.h"

/*
 * When each stream of the Viewer link is due.
 *
 * Publishing queues and does not send, so a stream published on every pass
 * keeps select() ready and the loop never waits. Measured before there was a
 * schedule: about 100 000 passes a second and 98.6% of a core for a client
 * subscribed to `receiver_state` alone, against 9.8% with no client
 * (`.scratch/web-visualization/issues/10-*`), and 234216 survey messages in
 * ten seconds.
 */

static enum viewer_stream_pacing pacing(int stream) {
    return viewer_stream_info(stream)->pacing;
}

/* A stream that has just gone out at `at`, in tuning 1. */
static struct viewer_schedule sent_at(enum viewer_stream stream, double at) {
    struct viewer_schedule s;

    viewer_schedule_init(&s);
    viewer_schedule_sent(&s, stream, at, 1);
    return s;
}

/*
 * Counts, so that a stream added makes somebody say which family it joined: a
 * panel that changes when somebody types does not wait for a block.
 */
static void test_every_stream_says_what_paces_it(void) {
    int n[3] = { 0, 0, 0 };
    int s;

    for (s = 0; s < VIEWER_STREAM_COUNT; s++) {
        const struct viewer_stream_info *info = viewer_stream_info(s);

        n[info->pacing]++;
        check_msg((info->seconds > 0.0) ==
                      (info->pacing == VIEWER_PACED_ON_TIME),
                  "%s has an interval when the clock paces it, and only "
                  "then\n", info->name);
    }
    check_int("the views are paced on data", n[VIEWER_PACED_ON_DATA], 15);
    check_int("the panels and the analysis charts on time",
              n[VIEWER_PACED_ON_TIME], 31);
    check_int("and command_result is a reply", n[VIEWER_PACED_ON_DEMAND], 1);
    check_int("which it is by name",
              pacing(VIEWER_STREAM_COMMAND_RESULT), VIEWER_PACED_ON_DEMAND);
    check_true("there is no row outside the enum",
               viewer_stream_info(VIEWER_STREAM_COUNT) == NULL &&
                   viewer_stream_info((enum viewer_stream)-1) == NULL);
}

/* Not also on a timer, which would send the same numbers again. */
static void test_a_data_stream_waits_for_a_block(void) {
    int s;

    for (s = 0; s < VIEWER_STREAM_COUNT; s++) {
        struct viewer_schedule at = sent_at(s, 0.0);

        if (pacing(s) != VIEWER_PACED_ON_DATA)
            continue;
        check_msg(!viewer_schedule_due(&at, s, 0, 3600.0, 2),
                  "%s waits for a block, whatever the clock says\n",
                  viewer_stream_info(s)->name);
        check_msg(viewer_schedule_due(&at, s, 1, 0.0, 1),
                  "%s goes out when one arrives\n",
                  viewer_stream_info(s)->name);
    }
}

static void test_a_timed_stream_keeps_its_interval(void) {
    int s;

    for (s = 0; s < VIEWER_STREAM_COUNT; s++) {
        struct viewer_schedule never, at = sent_at(s, 0.0);
        const struct viewer_stream_info *info = viewer_stream_info(s);

        if (info->pacing != VIEWER_PACED_ON_TIME)
            continue;
        viewer_schedule_init(&never);
        check_msg(viewer_schedule_due(&never, s, 0, 0.0, 1),
                  "%s: the first is due at once, block or no block\n",
                  info->name);
        check_msg(!viewer_schedule_due(&at, s, 1, 0.0, 1),
                  "%s: zero is a time, not never\n", info->name);
        check_msg(!viewer_schedule_due(&at, s, 1, info->seconds * 0.9, 1),
                  "%s: a block does not bring it forward\n", info->name);
        check_msg(viewer_schedule_due(&at, s, 0, info->seconds, 1),
                  "%s: due at its interval\n", info->name);
    }
}

/* Nobody may draw a quarter of a second under the frequency before. */
static void test_a_retune_is_told_at_once(void) {
    struct viewer_schedule at = sent_at(VIEWER_STREAM_RECEIVER_STATE, 10.0);

    check_true("in the same instant",
               viewer_schedule_due(&at, VIEWER_STREAM_RECEIVER_STATE, 0, 10.0,
                                   2));
    viewer_schedule_sent(&at, VIEWER_STREAM_RECEIVER_STATE, 10.0, 2);
    check_true("and once",
               !viewer_schedule_due(&at, VIEWER_STREAM_RECEIVER_STATE, 0,
                                    10.0, 2));
    at = sent_at(VIEWER_STREAM_LINK_HEALTH, 10.0);
    check_true("which is nothing to the link's health",
               !viewer_schedule_due(&at, VIEWER_STREAM_LINK_HEALTH, 0, 10.0,
                                    2));
}

static void test_a_reply_is_never_due(void) {
    struct viewer_schedule never;

    viewer_schedule_init(&never);
    check_true("on a block or not",
               !viewer_schedule_due(&never, VIEWER_STREAM_COMMAND_RESULT, 1,
                                    3600.0, 1) &&
                   !viewer_schedule_due(&never, VIEWER_STREAM_COMMAND_RESULT,
                                        0, 3600.0, 1));
}

/* Ten seconds of a loop that runs free at 100 kHz, which was the fault. */
static void test_a_free_running_loop_publishes_at_the_interval(void) {
    struct viewer_schedule s;
    int sent = 0, pass;

    viewer_schedule_init(&s);
    for (pass = 0; pass < 1000000; pass++) {
        double now = pass * 0.00001;

        if (viewer_schedule_due(&s, VIEWER_STREAM_RECEIVER_STATE, 0, now, 0)) {
            sent++;
            viewer_schedule_sent(&s, VIEWER_STREAM_RECEIVER_STATE, now, 0);
        }
    }
    check_int("a million passes send forty, not a million", sent, 40);
    check_true("and it is not so short as to become the loop's clock",
               VIEWER_STATE_SECONDS >= 1.0 / 15.26);
}

/*
 * `--duration`: never read inside this loop until a live test for a separate
 * ticket sat past it -- the other headless loop (decode/playback) has always
 * honoured its own duration, and this one checked only `stop_requested()`
 * (SIGINT/SIGTERM). Every `server --duration N` run before that fix outlived N
 * silently.
 */
static void test_no_budget_means_no_duration_limit(void) {
    check_int("0 (options.h's own \"unset\") never elapses",
              viewer_duration_elapsed(9999.0, 0.0), 0);
    check_int("neither does a negative value",
              viewer_duration_elapsed(9999.0, -1.0), 0);
}

static void test_the_duration_budget(void) {
    check_int("well before the budget, not elapsed",
              viewer_duration_elapsed(1.0, 5.0), 0);
    check_int("just before it, still not",
              viewer_duration_elapsed(4.999, 5.0), 0);
    check_int("at it exactly, elapsed",
              viewer_duration_elapsed(5.0, 5.0), 1);
    check_int("and past it",
              viewer_duration_elapsed(5.1, 5.0), 1);
    check_int("at the very start of the clock, a budget of 0 never trips",
              viewer_duration_elapsed(0.0, 0.0), 0);
}

int main(void) {
    test_every_stream_says_what_paces_it();
    test_a_data_stream_waits_for_a_block();
    test_a_timed_stream_keeps_its_interval();
    test_a_retune_is_told_at_once();
    test_a_reply_is_never_due();
    test_a_free_running_loop_publishes_at_the_interval();
    test_no_budget_means_no_duration_limit();
    test_the_duration_budget();
    return check_report("what paces each Viewer stream, and when one is due");
}
