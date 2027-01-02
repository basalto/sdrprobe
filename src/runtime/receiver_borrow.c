#include <stdio.h>

#include "core/hertz.h"
#include "runtime/app.h"
#include "runtime/debug_log.h"
#include "runtime/runtime.h"

/*
 * Borrowing the receiver, and giving it back in the order it was taken.
 *
 * The rule and the reason are in receiver_lease.h. These are the half that
 * touches hardware: they call `app_runtime.c`'s two retune functions and
 * nothing else, so rollback and spectrum invalidation are decided there.
 *
 * File playback is not a second tuning adapter. A capture holds one tuning,
 * retune_receiver() already refuses to move it, and every one of these
 * reports success without recording anything -- so a view can call them
 * unconditionally instead of wrapping each in `if (app->receiver_mode)`,
 * which is how three of the nine restore sites came to disagree about when
 * they applied.
 */

static struct receiver_tuning where_it_is(const struct app *app) {
    struct receiver_tuning here;

    here.center_hz = app->applied.frequency_hz;
    here.sample_rate_hz = app->applied.sample_rate_hz;
    return here;
}

/* The rate is only worth the more expensive path when it differs. */
static int go_to(struct app *app, hertz frequency, uint32_t sample_rate) {
    if (sample_rate != app->applied.sample_rate_hz)
        return retune_receiver_at_rate(app, frequency, sample_rate,
                                       app->applied.ppm);
    return retune_receiver(app, frequency, app->applied.ppm);
}

int receiver_borrow(struct app *app, struct receiver_lease_token *token,
                    receiver_busy_fn busy) {
    if (!app->receiver_mode)
        return 0;
    if (receiver_lease_acquire(&app->lease, where_it_is(app), busy, token) <
        0) {
        snprintf(app->receiver_error, sizeof(app->receiver_error),
                 "Too many screens are borrowing the receiver at once");
        return -1;
    }
    return 0;
}

int receiver_borrow_at(struct app *app, struct receiver_lease_token *token,
                       receiver_busy_fn busy, hertz frequency,
                       uint32_t sample_rate) {
    if (!app->receiver_mode)
        return retune_receiver(app, frequency, app->applied.ppm);
    if (receiver_borrow(app, token, busy) < 0)
        return -1;
    if (go_to(app, frequency,
              sample_rate ? sample_rate : app->applied.sample_rate_hz) < 0) {
        /* The retune already put the hardware back, so the snapshot describes
           a borrowing that never happened. */
        receiver_lease_cancel(&app->lease, token);
        return -1;
    }
    receiver_lease_left(&app->lease, token, where_it_is(app));
    return 0;
}

int receiver_tune_held(struct app *app,
                       const struct receiver_lease_token *token,
                       hertz frequency, uint32_t sample_rate) {
    struct receiver_tuning before = where_it_is(app);
    uint32_t got;

    if (!app->receiver_mode)
        return 0;
    if (go_to(app, frequency, sample_rate) < 0)
        return -1;
    got = app->applied.sample_rate_hz;
    if (got != sample_rate) {
        go_to(app, before.center_hz, before.sample_rate_hz);
        snprintf(app->receiver_error, sizeof(app->receiver_error),
                 "The receiver samples at %u and not %u", got, sample_rate);
        return -1;
    }
    receiver_lease_left(&app->lease, token, where_it_is(app));
    return 0;
}

int receiver_walk(struct app *app, const struct receiver_lease_token *token,
                  hertz frequency, uint32_t sample_rate, double *arrived) {
    if (go_to(app, frequency,
              sample_rate ? sample_rate : app->applied.sample_rate_hz) < 0)
        return -1;
    *arrived = monotonic_seconds();
    receiver_lease_left(&app->lease, token, where_it_is(app));
    return 0;
}

int receiver_moved(const struct app *app,
                   const struct receiver_lease_token *token) {
    return app->receiver_mode &&
           receiver_lease_moved(&app->lease, token, where_it_is(app));
}

int receiver_busy(const struct app *app) {
    return app->receiver_mode && receiver_lease_busy(&app->lease, app);
}

int receiver_restore_held(struct app *app,
                          const struct receiver_lease_token *token) {
    struct receiver_tuning back;

    if (!app->receiver_mode)
        return 0;
    if (receiver_lease_begin_return(&app->lease, token, &back) < 0) {
        debug_log_write("lease", "restore out of order, ignored");
        return -1;
    }
    if (go_to(app, back.center_hz, back.sample_rate_hz) < 0)
        return -1;
    receiver_lease_left(&app->lease, token, where_it_is(app));
    return 0;
}

int receiver_return(struct app *app, struct receiver_lease_token *token) {
    struct receiver_tuning back;

    if (!app->receiver_mode)
        return 0;
    if (!receiver_lease_token_active(token))
        return 0;               /* never borrowed, or already given back */
    if (receiver_lease_begin_return(&app->lease, token, &back) < 0) {
        /* An owner returning out of turn would put back a frequency belonging
           to somebody else. Refuse, change nothing, and say so: this is the
           failure the lease exists to make visible rather than silent. */
        debug_log_write("lease", "return out of order, refused");
        return -1;
    }
    /*
     * The current PPM, not the one in force when the tuning was borrowed. A
     * calibration applied while the receiver was lent out is deliberate
     * persistent state and must survive the return -- which is why the
     * snapshot has no third field to get this wrong with.
     */
    if (go_to(app, back.center_hz, back.sample_rate_hz) < 0)
        return -1;              /* the token stays live, and retryable */
    receiver_lease_finish_return(&app->lease, token);
    return 0;
}

int receiver_commit(struct app *app, struct receiver_lease_token *token) {
    if (!app->receiver_mode)
        return 0;
    if (!receiver_lease_token_active(token))
        return 0;
    if (receiver_lease_commit(&app->lease, token) < 0) {
        debug_log_write("lease", "commit out of order, refused");
        return -1;
    }
    return 0;
}
