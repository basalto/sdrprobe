#define _POSIX_C_SOURCE 200809L

#include <string.h>

#include "runtime/app.h"
#include "runtime/gps_clock.h"
#include "runtime/runtime.h"

/*
 * The GPS tab: one look at the receiver's clock every few seconds, kept
 * whether or not anybody is on it. It tunes nothing and borrows nothing.
 */

static int has_gps(const struct app *app) {
    return app->clock.known && app->clock.last.has_gps;
}

void update_gps(struct app *app, double now) {
    const struct device_clock *c = &app->clock.last;
    const struct calibration *cal = &app->cal;
    struct gps_look look;
    double offset;

    if (!receiver_clock_poll(&app->clock, &app->source, now))
        return;
    update_pulse_drift(app, now);
    if (!has_gps(app)) {
        app->gps.open = 0;
        return;
    }
    memset(&look, 0, sizeof(look));
    look.at = now;
    look.applied_ppm = (float)app->applied.ppm;
    look.answered = c->gps_answered != 0;
    look.fix = c->gps_answered && c->gps_fix;
    look.pulse = app->clock.pulse == RECEIVER_PULSE_ARRIVING;
    look.satellites = (short)c->gps_satellites;
    look.hdop = (float)c->gps_hdop;
    if (cal->pulse_fresh) {
        look.crystal = 1;
        look.crystal_ppm = (float)
            cal->pulse_crystal_ppm[(cal->pulse_count - 1) % PULSE_DRIFT_RECENT];
    }
    /* Just opened, the last pulse is from before the board listened to the GPS,
       and is anywhere in the second. One that has moved since is the GPS's. */
    if (look.pulse && gps_clock_offset(c, &offset) == 0) {
        look.clock = 1;
        look.clock_seconds = (float)offset;
    }
    gps_history_add(&app->gps.history, &look);
}

/* Over whatever is up, which goes on underneath: a decoder, a scan, or a
   calibration. */
int open_gps(struct app *app) {
    if (!has_gps(app))
        return -1;
    app->set.open = 0;
    app->gps.open = 1;
    return 0;
}
