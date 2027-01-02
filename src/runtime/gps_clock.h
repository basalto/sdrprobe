#ifndef GPS_CLOCK_H
#define GPS_CLOCK_H

#include "runtime/device_backend.h"

/*
 * How far this computer's clock is from GPS time.
 *
 * The pulse says when a second began and not which one; the sentence says
 * which one and not when. The device stamps the pulse on its own clock, and
 * that clock was read between two readings of the computer's, so the pulse is
 * known in the computer's time.
 *
 * **Which second is the trap**: one out looks steady and reads as a clock a
 * second wrong. A sentence is sent some time after the moment it names, and
 * was read some time after that, so its age at the pulse has to come out
 * between nothing and a second. Near either end it could be the next one's,
 * and the reading is refused. **An age past a second cannot be seen from here**:
 * it reads as a clock one second ahead. Sentences were 0.03 to 0.53 s old when
 * read, twice a second.
 */
#define GPS_CLOCK_AGE_MIN_NS 10000000LL
#define GPS_CLOCK_AGE_MAX_NS 900000000LL
#define GPS_CLOCK_PULSE_MAX_NS 1500000000LL    /* older, and one was missed */

/* Seconds the computer is ahead of GPS into `offset`; -1 when it cannot be
   told. */
static inline int gps_clock_offset(const struct device_clock *c,
                                   double *offset) {
    const long long second = 1000000000LL;
    long long since, pulse, named, begun, age;

    if (!c->gps_fix || !c->has_pulse || !c->has_now || c->gps_utc <= 0)
        return -1;
    since = c->now_at - c->pulse_at;
    if (since < 0 || since > GPS_CLOCK_PULSE_MAX_NS)
        return -1;
    pulse = c->now_wall - since;
    /* What the sentence makes of the pulse, its own age left out. */
    named = c->gps_utc - (c->gps_utc_wall - pulse);
    if (named <= 0)
        return -1;
    begun = (named + second - 1) / second * second;
    age = begun - named;
    if (age < GPS_CLOCK_AGE_MIN_NS || age > GPS_CLOCK_AGE_MAX_NS)
        return -1;
    *offset = (double)(pulse - begun) * 1e-9;
    return 0;
}

#endif /* GPS_CLOCK_H */
