/*
 * Borrowing the whole-cell rate for SIB1, and giving it back (ADR-0030).
 * lte_sib1_session.h decides; this is the half that moves the receiver.
 */

#include <string.h>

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
    if (!receiver_moved(app, &app->lte.sib1_token)) {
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
    in.first_pair = app->acq.raw_first_pair;
    return in;
}

/* What has settled of the current cell since `was`, and a line of the log for
   each. The operators and frequencies are the network's; the numbers that name
   a mast stay out. */
static int settled_since(const struct app *app,
                         const struct lte_sib1_cell *was) {
    const struct lte_sib1_session *s = &app->lte.sib1;
    const struct lte_sib1_cell *cell = lte_sib1_session_current(s);
    int settled = 0;

    if (!cell || !was->cell.prb)
        return 0;
    if (was->outcome == LTE_SIB1_WAITING && cell->outcome != LTE_SIB1_WAITING) {
        settled |= LTE_SETTLED_SIB1;
        if (cell->outcome == LTE_SIB1_ANSWERED) {
            debug_log_write("lte", "pci %d sib1 mcc %s mnc %s after %llu "
                            "blocks, %d copies, %.3f s", cell->cell.pci,
                            cell->message.plmn[0].mcc,
                            cell->message.plmn[0].mnc,
                            (unsigned long long)cell->blocks_tried,
                            cell->copies, cell->seconds);
        } else {
            char why[160];

            lte_sib1_session_status(s, why, sizeof(why));
            debug_log_write("lte", "pci %d %s", cell->cell.pci, why);
        }
    }
    if (lte_sib1_cell_open(was) && cell->outcome == LTE_SIB1_ANSWERED &&
        !lte_sib1_cell_open(cell)) {
        settled |= LTE_SETTLED_NR;
        debug_log_write("lte", "pci %d sib2 %s sib24 %s, %d 5G frequencies, "
                        "%.3f s", cell->cell.pci,
                        lte_si_state_name(cell->nr.offer_state),
                        lte_si_state_name(cell->nr.list_state),
                        cell->nr.sib24.count, cell->seconds);
    }
    return settled;
}

/* The current cell as it is, or one with nothing in it. */
static struct lte_sib1_cell as_it_was(const struct app *app) {
    const struct lte_sib1_cell *cell = lte_sib1_session_current(&app->lte.sib1);
    struct lte_sib1_cell none;

    memset(&none, 0, sizeof(none));
    return cell ? *cell : none;
}

static int sib1_reading(const struct app *app) {
    return lte_sib1_session_borrowing(&app->lte.sib1);
}

int lte_sib1_unstick(struct app *app) {
    struct lte_sib1_cell was = as_it_was(app);

    if (!lte_sib1_session_overdue(&app->lte.sib1, monotonic_seconds()))
        return 0;
    debug_log_write("lte", "sib1 past its limit with no block; giving the "
                    "rate back");
    return lte_sib1_give_back(app) < 0 ? -1 : settled_since(app, &was);
}

/* Look for the message in this block, and move the receiver if that is what
   it takes or if it is over.

   It reads the clock itself. `now` is not one clock here: the serve loop's
   counts from its own start and the headless loop's does not, and a limit
   measured between the two never passes. */
int lte_sib1_step(struct app *app) {
    struct lte_sib1_session *s = &app->lte.sib1;
    struct lte_sib1_cell was = as_it_was(app);
    struct lte_sib1_samples in = lte_sib1_samples_of(app);
    uint32_t want;

    if (lte_sib1_session_borrowing(s) &&
        receiver_moved(app, &app->lte.sib1_token)) {
        lte_sib1_give_back(app);
        return 0;
    }
    lte_sib1_session_feed(s, &in, monotonic_seconds(), &app->lte.sib1_work);
    if (lte_sib1_session_done(s))
        lte_sib1_give_back(app);

    /* Nobody asked for this retune, so it waits for a recording. */
    if (!acquisition_recording_status(&app->acq, NULL, NULL, 0) &&
        app->cal.drift_phase == DRIFT_IDLE &&
        (want = lte_sib1_session_wants(s, app->applied.sample_rate_hz,
                                       app->device.rate_max_hz)) != 0) {
        /* The time starts when the receiver has moved, not when asked. */
        if (receiver_borrow_at(app, &app->lte.sib1_token, sib1_reading,
                               app->applied.frequency_hz, want) < 0)
            lte_sib1_session_refused(s);
        else
            lte_sib1_session_borrowed(s, monotonic_seconds());
    }

    return settled_since(app, &was);
}
