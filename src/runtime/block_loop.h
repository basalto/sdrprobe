#ifndef BLOCK_LOOP_H
#define BLOCK_LOOP_H

struct app;

/*
 * The loop every scripted run is: take a block, process it, let the run's own
 * step make what it will of it, and go on until there is a reason to stop.
 *
 * A run brings its step and its report. Taking, processing, a source that
 * fails or ends, Ctrl-C and idling are here, so that they mean one thing in
 * all of them. The serve loop is not one: `frame_advance()` says what a block
 * advances there.
 */

/* One turn. There may be no block in it: a step has clocks of its own. */
struct block_turn {
    int have_new;       /* a block came, and is in `app->acq` and its ring */
    int have_spectrum;  /* and it was processed, to a spectrum */
    int ended;          /* the source has no more after this */
    double now;         /* monotonic_seconds(), before the processing */
};

enum block_next {
    BLOCK_WAIT,         /* nothing more to do until the next block */
    BLOCK_AGAIN,        /* more to do at once, block or none */
    BLOCK_DONE          /* the run is over */
};

typedef enum block_next (*block_step)(struct app *app,
                                      const struct block_turn *turn,
                                      void *run);

enum block_loop_end {
    BLOCK_LOOP_DONE,    /* the step said so */
    BLOCK_LOOP_STOPPED, /* Ctrl-C */
    BLOCK_LOOP_ENDED,   /* a capture ran out, and the step had no more to do */
    BLOCK_LOOP_FAILED   /* the source failed: said on stderr, and the reason is
                           in `app->receiver_error` */
};

/*
 * The block that came with a failure or an end is the last there is, and it is
 * stepped like any other. A failure is then the answer whatever the step made
 * of it, since a step may restart the worker and so lose the fact.
 *
 * `process` is whether blocks go through `process_block()`. A run that reads
 * the ring, or only records, leaves that out: at 5G's rates it costs more than
 * a block lasts.
 */
enum block_loop_end block_loop(struct app *app, int process, block_step step,
                               void *run);

#endif
