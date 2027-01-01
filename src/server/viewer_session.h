#ifndef VIEWER_SESSION_H
#define VIEWER_SESSION_H

#include <stdint.h>

#include "server/viewer_stream.h"

struct app;

/* Where a Viewer link listens when nothing names a port -- ADR-0027's
   loopback, an arbitrary but memorable high port nothing else on this
   machine is likely to want. */
#define VIEWER_SESSION_DEFAULT_PORT 8765

/*
 * `server`/`web`: drives ticket 02's advance step with no window,
 * builds ticket 03's view model each block, and publishes it over ticket
 * 04's WebSocket server (joined by src/server/viewer_link.c) instead of drawing
 * it. Runs until Ctrl-C (`stop_requested()`) or, for file playback, until
 * the capture ends.
 *
 * Does not start or stop acquisition -- like `survey_report_run()`, that is
 * the caller's (`run_headless()`, src/app/headless_run.c) to do around this
 * call, so a failure here still gets a clean shutdown from the one place that
 * already knows how.
 */
int viewer_session_run(struct app *app);

/*
 * When each stream last went out, and so which are due. A decision, and out
 * here because the loop it belongs to takes `struct app` (ADR-0012).
 *
 * It cannot see the shape of the loop: a publish written outside it is
 * invisible to a check, and `make bench-serve` is what shows one.
 */
struct viewer_schedule {
    /* Negative is never: a clock that starts with the loop has a real 0. */
    double published_at[VIEWER_STREAM_COUNT];
    uint32_t tuning_generation;     /* as last told in `receiver_state` */
};

static inline void viewer_schedule_init(struct viewer_schedule *s) {
    int i;

    for (i = 0; i < VIEWER_STREAM_COUNT; i++)
        s->published_at[i] = -1.0;
    s->tuning_generation = 0;
}

/*
 * Whether the stream goes out on this pass. One paced on data waits for a
 * block whatever the clock says; one paced on time does not wait for a block;
 * a reply never goes out from here.
 *
 * A retune is told at once, so that nobody draws a quarter of a second of
 * measurements under the frequency before it.
 */
static inline int viewer_schedule_due(const struct viewer_schedule *s,
                                      enum viewer_stream stream,
                                      int block_arrived, double now,
                                      uint32_t tuning_generation) {
    const struct viewer_stream_info *info = viewer_stream_info(stream);

    if (!info)
        return 0;
    switch (info->pacing) {
    case VIEWER_PACED_ON_DATA:
        return block_arrived != 0;
    case VIEWER_PACED_ON_TIME:
        if (stream == VIEWER_STREAM_RECEIVER_STATE &&
            tuning_generation != s->tuning_generation)
            return 1;
        return s->published_at[stream] < 0.0 ||
               now - s->published_at[stream] >= info->seconds;
    case VIEWER_PACED_ON_DEMAND:
        break;
    }
    return 0;
}

static inline void viewer_schedule_sent(struct viewer_schedule *s,
                                        enum viewer_stream stream, double now,
                                        uint32_t tuning_generation) {
    s->published_at[stream] = now;
    if (stream == VIEWER_STREAM_RECEIVER_STATE)
        s->tuning_generation = tuning_generation;
}

/*
 * Whether a `--duration` budget has run out. `duration_seconds <= 0` means
 * "no budget, run until Ctrl-C" -- options.h's own convention for the
 * field -- so this reads 0 (never elapsed) in that case rather than every
 * caller needing its own guard first.
 *
 * Out here for the same reason the schedule is: it is a decision (ADR-0012),
 * not a loop, and the loop it belongs to takes `struct app`. The
 * one caller, `viewer_session_run()`, had this inline as a bare comparison
 * until a live test for a separate ticket sat past its own `--duration` and
 * kept running -- the *other* loop in `headless_run.c` (decode/playback) has
 * always checked its duration; this one, added afterwards, checked only
 * `stop_requested()` (SIGINT/SIGTERM) and never this. Pulled out and pinned
 * here so it cannot regress unnoticed a second time.
 */
static inline int viewer_duration_elapsed(double now, double duration_seconds) {
    return duration_seconds > 0.0 && now >= duration_seconds;
}

#endif
