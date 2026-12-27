#ifndef FRAME_ADVANCE_H
#define FRAME_ADVANCE_H

#include "runtime/acquisition.h"

struct app;

/*
 * One block's worth of application state, advanced.
 *
 * What to compute this block, and the dispatch to whatever computes it.
 * `check-frame-advance` proves the dispatch -- which callee runs under which
 * tab, decode kind and whether a block arrived -- against fakes; each
 * technology's DSP has its own check.
 *
 * `now` is the caller's clock, never read from inside. `snapshot` is filled by
 * the block consumption and is the caller's to read afterward. Returns whether
 * a new spectrum came with this block.
 *
 * `fft_size` is the transform the caller wants the spectrum measured at
 * (`scope_requested_fft_size()`). A size this cannot use falls back to
 * `SDR_DSP_FFT_SIZE`.
 */
int frame_advance(struct app *app, struct slot_snapshot *snapshot, double now,
                  int fft_size);

#endif
