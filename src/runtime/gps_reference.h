#ifndef GPS_REFERENCE_H
#define GPS_REFERENCE_H

#include <math.h>
#include <string.h>

#include "runtime/device_backend.h"

/*
 * The receiver's crystal, measured against the GPS's pulse.
 *
 * Pulses are whole seconds apart. The device times them on a clock that runs
 * off the same crystal as its tuning, so however far from a whole second they
 * read is how far out the crystal is, whatever it is tuned to.
 *
 * **Only with a fix.** A GPS that sends its pulse without one runs it off a
 * crystal of its own, and this would measure that.
 */
#define GPS_REFERENCE_INTERVAL_SECONDS 0.25   /* a pulse is never skipped */
#define GPS_REFERENCE_RETRY_SECONDS 5.0       /* a silent GPS holds the loop */
#define GPS_REFERENCE_MAX_PPM 500.0           /* past any crystal: the device's
                                                 clock was set, not running */
#define GPS_REFERENCE_MAX_GAP_SECONDS 10
#define GPS_REFERENCE_SILENCE_SECONDS 3.0     /* without a new pulse */

struct gps_reference {
    int have_last;
    long long last;       /* nanoseconds, on the device's clock */
    double moved_at;      /* when `last` was first seen */
    double ask_at;
};

enum gps_reading {
    GPS_READING_SILENT = 0,
    GPS_READING_NO_FIX,
    GPS_READING_NO_PULSE,     /* a fix, and the pulses have stopped */
    GPS_READING_WAITING,      /* no new pulse, or the first one */
    GPS_READING_MEASURED
};

/* Whether the pulse may be believed: a fix, and pulses still coming. */
static inline int gps_reading_usable(enum gps_reading reading) {
    return reading == GPS_READING_WAITING || reading == GPS_READING_MEASURED;
}

/* What the clock says at `now`. `crystal_ppm` is set only for a measurement:
   positive for a crystal that runs fast. */
static inline enum gps_reading
gps_reference_observe(struct gps_reference *g, const struct device_clock *c,
                      double now, double *crystal_ppm) {
    long long gap, seconds;
    double ppm;

    if (!c->has_gps || !c->gps_answered || !c->has_pulse) {
        g->have_last = 0;
        return GPS_READING_SILENT;
    }
    if (!c->gps_fix) {
        g->have_last = 0;
        return GPS_READING_NO_FIX;
    }
    if (!g->have_last) {
        g->have_last = 1;
        g->last = c->pulse_at;
        g->moved_at = now;
        return GPS_READING_WAITING;
    }
    gap = c->pulse_at - g->last;
    if (gap == 0)
        return now - g->moved_at > GPS_REFERENCE_SILENCE_SECONDS
                   ? GPS_READING_NO_PULSE
                   : GPS_READING_WAITING;
    g->last = c->pulse_at;
    g->moved_at = now;
    seconds = (gap + 500000000LL) / 1000000000LL;
    if (gap < 0 || seconds < 1 || seconds > GPS_REFERENCE_MAX_GAP_SECONDS)
        return GPS_READING_WAITING;
    ppm = ((double)gap / ((double)seconds * 1e9) - 1.0) * 1e6;
    if (fabs(ppm) > GPS_REFERENCE_MAX_PPM)
        return GPS_READING_WAITING;
    *crystal_ppm = ppm;
    return GPS_READING_MEASURED;
}

/*
 * As the residual every other source measures: what the correction in force
 * leaves over, positive when the receiver reads high. A pulse measures the
 * crystal itself, which no correction moves, so left as it is each lock would
 * suggest correcting again.
 */
static inline double gps_reference_residual(int applied_ppm,
                                            double crystal_ppm) {
    return (double)applied_ppm - crystal_ppm;
}

#endif /* GPS_REFERENCE_H */
