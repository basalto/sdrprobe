/*
 * The LTE band scan's last pass: whose each cell it found is.
 *
 * The operator, the tracking area and the cell identity are in System
 * Information Block 1, which takes the whole-cell rate (ADR-0030). The sweep
 * cannot spend that on three hundred channels, and this has only the few that
 * held up. For each it finds the cell again, reads its broadcast, and lets
 * lte_sib1_step() borrow the rate, read the message and what the cell says
 * about 5G, and give the rate back.
 */

#include "runtime/app.h"
#include "runtime/runtime.h"

/* The session's account of this entry's cell, once its broadcast has read. */
static const struct lte_sib1_cell *account_of(const struct app *app,
                                              const struct lte_found_cell *e) {
    const struct lte_sib1_cell *cell = lte_sib1_session_current(&app->lte.sib1);

    return cell && cell->cell.pci == e->pci ? cell : NULL;
}

/* Tune to the entry the pass has come to, or to the first after it that the
   receiver will take. -1 when there is none left. */
static int tune_to_entry(struct app *app, double now) {
    struct lte_band_scan *scan = &app->lte.scan;

    while (scan->whose_index < scan->found_count &&
           retune_receiver(app, scan->found[scan->whose_index].frequency_hz,
                           app->applied.ppm) < 0)
        scan->found[scan->whose_index++].whose = LTE_WHOSE_REFUSED;
    if (scan->whose_index >= scan->found_count) {
        scan->asking_whose = 0;
        return -1;
    }
    lte_sib1_session_reset(&app->lte.sib1);
    lte_scan_looks_clear(&scan->looks);
    scan->step_started = scan->last_ran = now;
    scan->settled = 0;
    return 0;
}

int lte_whose_begin(struct app *app, double now) {
    app->lte.scan.asking_whose = 1;
    app->lte.scan.whose_index = 0;
    return tune_to_entry(app, now);
}

/*
 * Find the entry's cell in this block and read its broadcast, which says how
 * wide the cell is. The others that read go to the session too, and before it:
 * a stronger one has to be known to be taken out of this one's message.
 */
static void look_for_broadcast(struct app *app, struct lte_found_cell *entry) {
    const struct signal_frame *frame = &app->frame;
    struct lte_cell_read cells[LTE_CELLS_READ_MAX];
    int count, i, wanted;

    if (frame->pair_count < LTE_HALF_FRAME_SAMPLES + LTE_FFT_SIZE)
        return;
    app->lte.scan.looks.taken++;
    count = lte_cells_read(frame->i_samples, frame->q_samples,
                           frame->pair_count,
                           (double)app->applied.sample_rate_hz,
                           app->device.full_scale, &app->lte.remainder, cells);
    for (wanted = 0; wanted < count && (cells[wanted].cell.pci != entry->pci ||
                                        !cells[wanted].read); wanted++)
        ;
    if (wanted == count)
        return;
    entry->read = 1;
    for (i = 0; i < count; i++)
        if (i != wanted && cells[i].read)
            lte_sib1_session_observe(&app->lte.sib1, app->applied.frequency_hz,
                                     &cells[i].cell, &cells[i].mib);
    lte_sib1_session_observe(&app->lte.sib1, app->applied.frequency_hz,
                             &cells[wanted].cell, &cells[wanted].mib);
}

int lte_whose_step(struct app *app, double now, int have_block) {
    struct lte_band_scan *scan = &app->lte.scan;
    struct lte_found_cell *entry = &scan->found[scan->whose_index];
    int late;

    /* Held still, and perhaps moved. The time it had left went by with nobody
       asking, so this cell begins again. */
    if (now - scan->last_ran >= LTE_SCAN_PAUSE_SECONDS &&
        lte_sib1_give_back(app) == 0)
        return tune_to_entry(app, now) < 0;
    scan->last_ran = now;
    if (!lte_scan_settled(&scan->settled, &scan->step_started, now))
        return 0;
    if (!have_block) {
        lte_sib1_unstick(app);
    } else {
        if (!account_of(app, entry))
            look_for_broadcast(app, entry);
        if (account_of(app, entry))
            lte_sib1_step(app);
    }
    late = now - scan->step_started >= LTE_SCAN_WHOSE_SECONDS;
    if (late) {
        lte_sib1_session_stop(&app->lte.sib1);
        lte_sib1_give_back(app);
    }
    /* Everything else here is at the narrow rate, the next cell included. */
    if (lte_sib1_session_borrowing(&app->lte.sib1))
        return 0;
    entry->whose = lte_scan_whose(account_of(app, entry),
                                  app->lte.sib1.extended_cp,
                                  scan->looks.taken, late, &entry->sib1);
    if (entry->whose == LTE_WHOSE_READ)
        entry->nr = account_of(app, entry)->nr;
    /* A cell heard whole at the scan's own rate borrows nothing, and may have
       more to say. */
    if (!late && (entry->whose == LTE_WHOSE_UNASKED ||
                  (entry->whose == LTE_WHOSE_READ &&
                   lte_sib1_cell_open(account_of(app, entry)))))
        return 0;
    scan->whose_index++;
    return tune_to_entry(app, now) < 0;
}

void lte_whose_keep_answer(struct app *app) {
    const struct lte_sib1_cell *cell = lte_sib1_session_current(&app->lte.sib1);
    int i;

    for (i = 0; cell && cell->outcome == LTE_SIB1_ANSWERED &&
                i < app->lte.scan.found_count; i++) {
        struct lte_found_cell *entry = &app->lte.scan.found[i];

        if (entry->pci != cell->cell.pci ||
            !lte_sib1_session_on_carrier(&app->lte.sib1, entry->frequency_hz))
            continue;
        entry->whose = LTE_WHOSE_READ;
        entry->sib1 = cell->message;
        lte_says_nr_keep(&entry->nr, &cell->nr);
    }
}
