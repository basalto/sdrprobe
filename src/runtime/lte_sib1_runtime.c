/*
 * Borrowing the whole-cell rate for SIB1, and giving it back (ADR-0030).
 * lte_sib1_session.h decides; this is the half that moves the receiver.
 */

#include "runtime/app.h"
#include "runtime/debug_log.h"
#include "runtime/runtime.h"

/*
 * Give the whole-cell rate back.
 *
 * Whoever wants the receiver next calls this first, whatever the read had got
 * to: everything else LTE does is at 1.92 MS/s. If somebody retuned meanwhile,
 * by however little, only the rate goes back. The place they chose stays.
 *
 * Returns -1 when the receiver refuses. The claim then stands, and the next
 * block of this view asks again.
 */
int lte_sib1_give_back(struct app *app) {
    struct lte_sib1_session *s = &app->lte.sib1;
    int back;

    if (!lte_sib1_session_borrowing(s))
        return 0;
    if (app->applied.frequency_hz == app->lte.sib1_tuned_hz) {
        back = receiver_return(app, &app->lte.sib1_token);
    } else {
        back = retune_receiver_at_rate(app, app->applied.frequency_hz,
                                       (uint32_t)LTE_SAMPLE_RATE_HZ,
                                       app->applied.ppm);
        if (back == 0)
            receiver_commit(app, &app->lte.sib1_token);
    }
    if (back == 0)
        lte_sib1_session_returned(s);
    return back;
}

/* Give the claim up with the rate as it is, for a caller about to set it. */
void lte_sib1_let_go(struct app *app) {
    receiver_commit(app, &app->lte.sib1_token);
    lte_sib1_session_returned(&app->lte.sib1);
}

/* The block just taken. */
struct lte_sib1_samples lte_sib1_samples_of(const struct app *app) {
    struct lte_sib1_samples in;

    in.i = app->frame.i_samples;
    in.q = app->frame.q_samples;
    in.count = app->frame.pair_count;
    in.rate = (double)app->applied.sample_rate_hz;
    in.started_at = app->acq.raw_ended_at - (double)in.count / in.rate;
    return in;
}

int lte_sib1_unstick(struct app *app) {
    if (!lte_sib1_session_overdue(&app->lte.sib1, monotonic_seconds()))
        return 0;
    debug_log_write("lte", "sib1 past its limit with no block; giving the "
                    "rate back");
    return lte_sib1_give_back(app) < 0 ? -1 : 1;
}

/* Look for the message in this block, and move the receiver if that is what
   it takes or if it is over.

   It reads the clock itself. `now` is not one clock here: the serve loop's
   counts from its own start and the headless loop's does not, and a limit
   measured between the two never passes. */
int lte_sib1_step(struct app *app) {
    struct lte_sib1_session *s = &app->lte.sib1;
    const struct lte_sib1_cell *cell;
    enum lte_sib1_outcome was;
    struct lte_sib1_samples in = lte_sib1_samples_of(app);
    uint32_t want;

    if (lte_sib1_session_borrowing(s) &&
        app->applied.frequency_hz != app->lte.sib1_tuned_hz) {
        lte_sib1_give_back(app);
        return 0;
    }
    cell = lte_sib1_session_current(s);
    was = cell ? cell->outcome : LTE_SIB1_WAITING;
    lte_sib1_session_feed(s, &in, monotonic_seconds(), &app->lte.sib1_work);
    if (lte_sib1_session_done(s))
        lte_sib1_give_back(app);

    /* Nobody asked for this retune, so it waits for a recording. */
    if (!acquisition_recording_status(&app->acq, NULL, NULL, 0) &&
        app->cal.drift_phase == DRIFT_IDLE &&
        (want = lte_sib1_session_wants(s, app->applied.sample_rate_hz,
                                       app->device.rate_max_hz)) != 0) {
        /* The time starts when the receiver has moved, not when asked. */
        if (receiver_borrow_at(app, &app->lte.sib1_token,
                               app->applied.frequency_hz, want) < 0)
            lte_sib1_session_refused(s);
        else {
            app->lte.sib1_tuned_hz = app->applied.frequency_hz;
            lte_sib1_session_borrowed(s, monotonic_seconds());
        }
    }

    cell = lte_sib1_session_current(s);
    if (!cell || cell->outcome == was || cell->outcome == LTE_SIB1_WAITING)
        return 0;
    if (cell->outcome == LTE_SIB1_ANSWERED) {
        debug_log_write("lte", "pci %d sib1 mcc %s mnc %s after %llu blocks, "
                        "%d copies, %.3f s", cell->cell.pci,
                        cell->message.plmn[0].mcc,
                        cell->message.plmn[0].mnc,
                        (unsigned long long)cell->blocks_tried, cell->copies,
                        cell->seconds);
    } else {
        char why[160];
        lte_sib1_session_status(s, why, sizeof(why));
        debug_log_write("lte", "pci %d %s", cell->cell.pci, why);
    }
    return 1;
}
