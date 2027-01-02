#ifndef RECEIVER_CLOCK_H
#define RECEIVER_CLOCK_H

#include <string.h>

#include "runtime/calibration_gate.h"
#include "runtime/device_backend.h"
#include "runtime/gps_reference.h"

/*
 * What the receiver's clock and GPS last said, what its pulse is good for, and
 * when to ask again.
 *
 * Whoever wants the pulse reads the verdict here: the health dot, the GPS tab
 * and the computer's clock. A calibration times it four times a second and
 * keeps the last one itself, by the same rule (gps_reference.h).
 *
 * Asked from the serve loop, so the price matters: on the B210 a whole read
 * is about half a millisecond while it streams. A GPS that has stopped
 * answering can make the driver wait for it instead, so one that did not
 * answer is left alone for longer.
 */
#define RECEIVER_CLOCK_INTERVAL_SECONDS 5.0
#define RECEIVER_CLOCK_RETRY_SECONDS 60.0

/* How far out the crystal is, from one reading a look: judged from three, over
   the last minute. */
#define RECEIVER_CLOCK_CRYSTAL_MIN 3
#define RECEIVER_CLOCK_CRYSTAL_RECENT 12

/* Whether a pulse comes at all. One does without a fix, off the GPS's own
   crystal, so this is not whether to believe it: `reading` is. */
enum receiver_pulse {
    RECEIVER_PULSE_UNKNOWN = 0,   /* one look: nothing to compare it with */
    RECEIVER_PULSE_ABSENT,
    RECEIVER_PULSE_ARRIVING
};

struct receiver_clock {
    int known;                    /* `last` holds an answer */
    struct device_clock last;
    enum receiver_pulse pulse;
    enum gps_reading reading;     /* what the last look made of the pulse */
    struct gps_reference timing;
    /* The crystal and not the residual, so a correction changing leaves them
       standing. Read through the two functions below. */
    double crystal_ppm[RECEIVER_CLOCK_CRYSTAL_RECENT];
    int crystal_count;            /* since the pulse could last not be
                                     believed; the ring holds the last */
    double ask_at;
};

/* The last pulse is the GPS's and began a second of its time: there is a fix,
   and it has moved since the look before. Just opened, the last pulse is from
   before the board listened to the GPS, and is anywhere in the second. */
static inline int receiver_clock_believed(const struct receiver_clock *c) {
    return gps_reading_usable(c->reading) && c->pulse == RECEIVER_PULSE_ARRIVING;
}

/* And it is a whole number of seconds from one that was the GPS's too, which
   is what times the crystal. */
static inline int receiver_clock_timed(const struct receiver_clock *c) {
    return c->reading == GPS_READING_MEASURED;
}

/* What that look alone read. Only when it timed one. */
static inline double receiver_clock_last_crystal(const struct receiver_clock *c)
{
    return c->crystal_ppm[(c->crystal_count - 1) %
                          RECEIVER_CLOCK_CRYSTAL_RECENT];
}

/* The crystal's error over the last minute, and how many readings that is: 0
   while there are too few to say. */
static inline int receiver_clock_crystal(const struct receiver_clock *c,
                                         double *ppm) {
    int held = c->crystal_count < RECEIVER_CLOCK_CRYSTAL_RECENT
                   ? c->crystal_count : RECEIVER_CLOCK_CRYSTAL_RECENT;
    double spread;

    if (held < RECEIVER_CLOCK_CRYSTAL_MIN)
        return 0;
    robust_center_spread(c->crystal_ppm, held, ppm, &spread);
    return held;
}

static inline void receiver_clock_time_pulse(struct receiver_clock *c,
                                             double now) {
    double ppm = 0.0;

    c->reading = gps_reference_observe(&c->timing, &c->last, now, &ppm);
    /* What came before a gap is not what is so after it. */
    if (!gps_reading_usable(c->reading))
        c->crystal_count = 0;
    if (c->reading == GPS_READING_MEASURED)
        c->crystal_ppm[c->crystal_count++ % RECEIVER_CLOCK_CRYSTAL_RECENT] =
            ppm;
}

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
        receiver_clock_time_pulse(c, now);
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
    receiver_clock_time_pulse(c, now);
    c->ask_at = now + (next.has_gps && !next.gps_answered
                           ? RECEIVER_CLOCK_RETRY_SECONDS
                           : RECEIVER_CLOCK_INTERVAL_SECONDS);
    return 1;
}

#endif /* RECEIVER_CLOCK_H */
