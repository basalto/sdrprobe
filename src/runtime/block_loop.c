#define _POSIX_C_SOURCE 200809L

#include "runtime/block_loop.h"

#include <stdio.h>
#include <time.h>

#include "runtime/app.h"
#include "runtime/runtime.h"

/* The shortest block, at 30.72 MS/s, lasts 4 ms, and one is lost if another
   comes first. */
#define IDLE_NANOSECONDS 1000000L

enum block_loop_end block_loop(struct app *app, int process, block_step step,
                               void *run) {
    const struct timespec idle = { 0, IDLE_NANOSECONDS };

    while (!stop_requested()) {
        struct slot_snapshot source;
        struct block_turn turn = { 0, 0, 0, 0.0 };
        enum block_next next = BLOCK_WAIT;

        turn.have_new = consume_latest(&app->acq, &source);
        turn.ended = source.worker_done;
        turn.now = monotonic_seconds();
        if (turn.have_new && process)
            turn.have_spectrum =
                process_block(app, turn.now, scope_requested_fft_size(app)) > 0;
        if (turn.have_new || !source.worker_failed)
            next = step(app, &turn, run);
        if (source.worker_failed) {
            snprintf(app->receiver_error, sizeof(app->receiver_error), "%s",
                     source.worker_error);
            fprintf(stderr, "Acquisition failed: %s\n", source.worker_error);
            return BLOCK_LOOP_FAILED;
        }
        if (next == BLOCK_DONE)
            return BLOCK_LOOP_DONE;
        if (next == BLOCK_WAIT && turn.ended)
            return BLOCK_LOOP_ENDED;
        if (next == BLOCK_WAIT && !turn.have_new)
            nanosleep(&idle, NULL);
    }
    return BLOCK_LOOP_STOPPED;
}
