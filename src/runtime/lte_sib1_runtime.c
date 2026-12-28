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
 * only the rate goes back. The place they chose stays.
 */
void lte_sib1_give_back(struct app *app) {
    struct lte_sib1_session *s = &app->lte.sib1;
    int back;

    if (!s->borrowed)
        return;
    if (lte_sib1_session_on_carrier(s, app->applied.frequency_hz)) {
        back = receiver_return(app, &app->lte.sib1_token);
    } else {
        back = retune_receiver_at_rate(app, app->applied.frequency_hz,
                                       (uint32_t)LTE_SAMPLE_RATE_HZ,
                                       app->applied.ppm);
        if (back == 0)
            receiver_commit(app, &app->lte.sib1_token);
    }
    /* A refusal leaves the claim standing, and the next block asks again. */
    if (back == 0)
        lte_sib1_session_returned(s);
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
    uint32_t want;

    if (s->borrowed &&
        !lte_sib1_session_on_carrier(s, app->applied.frequency_hz)) {
        lte_sib1_give_back(app);
        return 0;
    }
    cell = lte_sib1_session_current(s);
    was = cell ? cell->outcome : LTE_SIB1_WAITING;
    lte_sib1_session_feed(s, app->frame.i_samples, app->frame.q_samples,
                          app->frame.pair_count,
                          (double)app->applied.sample_rate_hz,
                          app->acq.raw_ended_at, monotonic_seconds(),
                          &app->lte.sib1_work);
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
        else
            lte_sib1_session_borrowed(s, monotonic_seconds());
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
