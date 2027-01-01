#define _POSIX_C_SOURCE 200809L

#include "runtime/frame_advance.h"
#include "runtime/runtime.h"

int frame_advance(struct app *app, struct slot_snapshot *snapshot, double now,
                  int fft_size) {
    int have_new, spectrum_updated;

    decay_spectrum_peak(app, now);
    have_new = consume_latest(&app->acq, snapshot);
    spectrum_updated = have_new ? process_block(app, now, fft_size) : 0;
    if (spectrum_updated) {
        update_scan(app);
        update_calibration_measurement(app);
    }

    /*
     * Every frame, and `spectrum_updated` says whether a block came with it.
     * The survey's machine has decisions on both clocks: a look is counted
     * only when a block arrives, while a step that has already heard
     * something is over on time alone.
     */
    update_startup(app, spectrum_updated);
    if (app->tab == TAB_SURVEY && !app->cal.open)
        update_survey(app, now, spectrum_updated);
    if (have_new && app->tab == TAB_DECODE &&
        app->decode == DECODE_ADSB && !app->cal.open)
        update_adsb(app, now);
    if (have_new && app->tab == TAB_DECODE &&
        app->decode == DECODE_GSM && !app->cal.open)
        update_gsm_sch(app, now);
    /* Every block, and only when one arrived: a TETRA downlink is continuous
       and each block carries several synchronization bursts, so there is
       nothing to carry between them. */
    if (have_new && app->tab == TAB_DECODE &&
        app->decode == DECODE_TETRA && !app->cal.open)
        update_tetra(app, now);
    if (have_new && app->tab == TAB_DECODE &&
        app->decode == DECODE_SRD && !app->cal.open)
        update_srd(app, now);
    if (app->tab == TAB_DECODE && app->decode == DECODE_LTE &&
        !app->cal.open) {
        /* The scan drives the tuning, so it runs every frame and not only
           when a block arrives: most of its time is spent waiting for the
           tuner to settle, and nothing arrives worth having then. */
        update_lte_scan(app, now, have_new);
        if (have_new && !lte_scan_session_running(&app->lte.scan))
            update_lte(app, now);
        else if (!have_new)
            lte_sib1_unstick(app);
    }
    /* Every frame, as LTE's scan is, and nothing else: a cell is looked for in
       80 ms of the ring, and a block is a tenth of that. */
    if (app->tab == TAB_DECODE && app->decode == DECODE_NR && !app->cal.open)
        update_nr(app, snapshot->worker_done);
    if (app->tab == TAB_DECODE && app->decode == DECODE_FM) {
        /* Every block, and only when one arrived: the pilot loop is a
           continuous thing and a block skipped is a quarter second of its
           lock thrown away. While the scan is walking the band it owns the
           receiver and feeds the chain itself. */
        update_fm_scan(app, now, have_new);
        if (have_new && !fm_scan_session_running(&app->fm.scan))
            update_fm(app, now);
    }
    update_drift_check(app, spectrum_updated);

    return spectrum_updated;
}
