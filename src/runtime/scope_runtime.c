/* The Scope's per-block work: the spectrum peak's decay. */

#include "runtime/app.h"
#include "runtime/runtime.h"

void decay_spectrum_peak(struct app *app, double now) {
    signal_frame_decay_peak(&app->frame, now, PEAK_DECAY_DB_PER_SECOND);
}

void view_scope_defaults(struct app *app) {
    app->sv.fft_size = SDR_DSP_FFT_SIZE;
    app->waterfall_lower_dbfs = SDR_DSP_DBFS_FLOOR;
}
