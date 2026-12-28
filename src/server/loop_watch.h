#ifndef LOOP_WATCH_H
#define LOOP_WATCH_H

#include <stdio.h>
#include <string.h>

/*
 * Whether the serve loop is keeping up, and which part of it is not.
 *
 * A block arrives every 65.5 ms and the loop that decodes it also serves the
 * browser, so a pass longer than a block drops one (ADR-0002) and leaves the
 * page waiting. Nothing said so: measuring a survey candidate took 600 ms a
 * pass and was found by accident. `make bench-dsp` times the stages somebody
 * thought to list; this times the loop, whatever is in it.
 *
 * A pass that moved the receiver is counted apart. A retune costs about a
 * tenth of a second and is the receiver's time, not this program's.
 *
 * It decides and formats; the caller has the clock and the log.
 */

enum loop_part {
    LOOP_ADVANCE = 0,    /* the block: transform, decode, whatever is up */
    LOOP_PUBLISH,        /* what a Viewer is shown, built and queued */
    LOOP_LINK,           /* sockets, and the commands that came in on them */
    LOOP_PARTS
};

struct loop_pass {
    double seconds[LOOP_PARTS];    /* without the time spent only waiting */
    double block_seconds;          /* what one block covers: the budget */
    int had_block;
    int retuned;
};

/* No more often than this: the log is not a trace of every block. */
#define LOOP_WATCH_QUIET_SECONDS 10.0

struct loop_watch {
    char screen[16];
    int blocks;                    /* passes with a block and no retune */
    double block_total;            /* and how long those took */
    double worst;                  /* of any pass that did not retune */
    enum loop_part worst_part;
    int slow;                      /* passes over budget */
    int retunes;
    int unsaid;                    /* slow passes since the last line */
    double said_at;                /* negative for never */
};

static inline const char *loop_part_name(enum loop_part part) {
    switch (part) {
    case LOOP_ADVANCE: return "block";
    case LOOP_PUBLISH: return "publish";
    case LOOP_LINK:    return "link";
    case LOOP_PARTS:   break;
    }
    return "unknown";
}

static inline void loop_watch_begin(struct loop_watch *w, const char *screen) {
    memset(w, 0, sizeof(*w));
    snprintf(w->screen, sizeof(w->screen), "%s", screen);
    w->said_at = -1.0;
}

/* One pass. Returns 1 when `line` holds something to log. */
static inline int loop_watch_pass(struct loop_watch *w,
                                  const struct loop_pass *pass, double now,
                                  char *line, size_t size) {
    double total = 0.0;
    enum loop_part longest = LOOP_ADVANCE;
    int i;

    for (i = 0; i < LOOP_PARTS; i++) {
        total += pass->seconds[i];
        if (pass->seconds[i] > pass->seconds[longest])
            longest = (enum loop_part)i;
    }
    if (pass->retuned) {
        w->retunes++;
        return 0;
    }
    if (pass->had_block) {
        w->blocks++;
        w->block_total += total;
    }
    if (total > w->worst) {
        w->worst = total;
        w->worst_part = longest;
    }
    if (!(pass->block_seconds > 0.0) || total <= pass->block_seconds)
        return 0;
    w->slow++;
    w->unsaid++;
    if (w->said_at >= 0.0 && now - w->said_at < LOOP_WATCH_QUIET_SECONDS)
        return 0;
    snprintf(line, size,
             "slow on %s: %.1f ms against %.1f (block %.1f, publish %.1f, "
             "link %.1f), %d since last said",
             w->screen, total * 1e3, pass->block_seconds * 1e3,
             pass->seconds[LOOP_ADVANCE] * 1e3,
             pass->seconds[LOOP_PUBLISH] * 1e3,
             pass->seconds[LOOP_LINK] * 1e3, w->unsaid);
    w->unsaid = 0;
    w->said_at = now;
    return 1;
}

/* What a screen cost while it was up. Returns 0 when it saw no block. */
static inline int loop_watch_summary(const struct loop_watch *w, char *line,
                                     size_t size) {
    if (w->blocks <= 0)
        return 0;
    snprintf(line, size,
             "%s: %d blocks, mean %.1f ms, worst %.1f (%s), %d slow, "
             "%d retunes",
             w->screen, w->blocks, w->block_total / w->blocks * 1e3,
             w->worst * 1e3, loop_part_name(w->worst_part), w->slow,
             w->retunes);
    return 1;
}

#endif
