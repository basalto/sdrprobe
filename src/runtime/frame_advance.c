#define _POSIX_C_SOURCE 200809L

#include "runtime/decode_view.h"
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
    /* A block belongs to whoever has the receiver. */
    if (!receiver_lent_to_recheck(app)) {
        if (app->tab == TAB_SURVEY && !app->cal.open)
            update_survey(app, now, spectrum_updated);
        decode_view_step(app, now, have_new, snapshot->worker_done);
    }
    update_drift_check(app, spectrum_updated);

    return spectrum_updated;
}
