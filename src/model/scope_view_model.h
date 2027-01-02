#ifndef SCOPE_VIEW_MODEL_H
#define SCOPE_VIEW_MODEL_H

#include <stddef.h>
#include <stddef.h>
#include <stdint.h>

#include "model/receiver_view_model.h"
#include "core/sdr_dsp.h"

struct signal_frame;
struct scope_view;
struct acquisition_recording;
struct receiver_applied;
struct device_profile;

/*
 * What the Scope's four charts show, as plain data -- no geometry and no
 * colour. This is the seam ADR-0027 calls a State update:
 * `scope_view_model_build()` fills one from `struct app` once a block, and the
 * Viewer link serialises it rather than deriving a second description of the
 * same screen.
 *
 * It says **what** the block measured, not where any of it goes on screen.
 * Geometry stays with the browser, whose font metrics decide it (see ADR-0027
 * and its amendment).
 *
 * The zoom, the pan, a plot-width reduction and the waterfall's history stay
 * out of it: they mean something only against one page's own geometry, so the
 * browser keeps them.
 */
struct scope_view_model {
    int have_samples;

    /*
     * What the receiver is doing, embedded rather than restated: the
     * frequency axis is drawn against `receiver.center_hz` and
     * `receiver.sample_rate_hz`, and ADR-0027's staleness rule is decided
     * by `receiver.tuning_generation`. The charts read these; they do not
     * own them, and a second copy that agrees today is the shape this
     * repository keeps paying for (`layer-boundaries/issues/03-*`, item 4).
     */
    struct receiver_view_model receiver;

    /* The one device-profile fact the charts read that is not the
       receiver's -- full scale sits on the model above. */
    float physical_magnitude_max;

    /* The spectrum: average and peak hold in dBFS, capacity
       SDR_DSP_FFT_MAX, `spectrum_bins` of it filled. */
    int spectrum_ready;
    int spectrum_bins;
    int spectrum_windows;
    const float *spectrum_average;
    const float *spectrum_peak;

    /* This block's own magnitude series (`pair_count` entries) and its scalar
       summary -- not the plot-width reduction a chart draws; see the file
       comment. */
    const float *magnitudes;
    size_t pair_count;
    float magnitude_min;
    float magnitude_mean;
    float magnitude_max;
    double duration_ms;

    /* The signal statistics the HUD and a Viewer both read. */
    int signal_stats_ready;
    struct sdr_signal_stats signal_stats;
};

/*
 * Fills `out` from the current state of `app`. Reads only plain fields -- no
 * I/O -- so `check-scope-view-model` links `-lm` alone against it.
 *
 * The pointers `out` receives point into `app`'s own storage (the
 * frame): valid for as long as
 * `app` is not advanced again, which is exactly the one frame this is built
 * for. It is not a snapshot to keep past that frame.
 */
/*
 * What the Scope's model is built from, and all of it.
 *
 * A struct rather than six parameters, on the precedent `signal_frame_input`
 * already sets here: a builder that takes a `const struct app *` makes the
 * contract depend on everything the application does, and made this suite
 * fill a nine-megabyte struct to set four fields
 * (`.scratch/layer-boundaries/issues/03-*`).
 *
 * `tab` and `decode` are `enum active_tab` and `enum decode_kind` as ints,
 * the way `struct app` holds them. What travels to a reader is neither --
 * `screen` is the name they collapse to.
 */
struct scope_view_model_input {
    const struct signal_frame *frame;
    const struct scope_view *sv;
    const struct receiver_applied *applied;
    const struct device_profile *device;
    int tab;
    int decode;
    /* Whether an overlay is up. They outrank the tab in the screen name,
       because that is what is showing (ADR-0008). */
    int settings_open;
    int calibration_open;
    int gps_open;
    /* `app->receiver_mode`: a receiver rather than a capture. */
    int live;
    /* The recorder's own account, read by the caller because it takes a lock.
       NULL when there is none to give. */
    const struct acquisition_recording *recording;
    /* What is picked off a waterfall, or NULL. */
    const struct signal_view_model *signal;
    /* The waterfall's colour floor (app->waterfall_lower_dbfs), carried onto
       receiver_state so a Viewer colours the rows over the same range the
       window does. */
    float waterfall_floor_dbfs;
};

void scope_view_model_build(const struct scope_view_model_input *in,
                            struct scope_view_model *out);

#endif
