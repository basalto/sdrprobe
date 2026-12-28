#ifndef RECEIVER_CLOCK_H
#define RECEIVER_CLOCK_H

#include <string.h>

#include "runtime/device_backend.h"

/*
 * What the receiver's clock and GPS last said, and when to ask again.
 *
 * Asked from the serve loop, so the price matters: on the B210 a whole read
 * is about half a millisecond while it streams. A GPS that has stopped
 * answering can make the driver wait for it instead, so one that did not
 * answer is left alone for longer.
 */
#define RECEIVER_CLOCK_INTERVAL_SECONDS 5.0
#define RECEIVER_CLOCK_RETRY_SECONDS 60.0

enum receiver_pulse {
    RECEIVER_PULSE_UNKNOWN = 0,   /* one look: nothing to compare it with */
    RECEIVER_PULSE_ABSENT,
    RECEIVER_PULSE_ARRIVING
};

struct receiver_clock {
    int known;                    /* `last` holds an answer */
    struct device_clock last;
    enum receiver_pulse pulse;
    double ask_at;
};

/*
 * Ask if it is time to, and say whether it was: `now` is any clock that only
 * goes forward.
 *
 * A pulse is seen by the time of the last one having moved between two looks,
 * which are several pulses apart.
 */
static inline int receiver_clock_poll(struct receiver_clock *c,
                                       struct device_session *source,
                                      double now) {
    struct device_clock next;

    if (now < c->ask_at)
        return 0;
    memset(&next, 0, sizeof(next));
    if (device_clock_status(source, &next) < 0) {
        c->known = 0;
        c->pulse = RECEIVER_PULSE_UNKNOWN;
        memset(&c->last, 0, sizeof(c->last));
        c->ask_at = now + RECEIVER_CLOCK_RETRY_SECONDS;
        return 1;
    }
    if (!next.has_pulse || !c->known || !c->last.has_pulse)
        c->pulse = RECEIVER_PULSE_UNKNOWN;
    else
        c->pulse = next.pulse_at != c->last.pulse_at ? RECEIVER_PULSE_ARRIVING
                                                     : RECEIVER_PULSE_ABSENT;
    c->last = next;
    c->known = 1;
    c->ask_at = now + (next.has_gps && !next.gps_answered
                           ? RECEIVER_CLOCK_RETRY_SECONDS
                           : RECEIVER_CLOCK_INTERVAL_SECONDS);
    return 1;
}

#endif /* RECEIVER_CLOCK_H */
