# 47 - Keep the waterfall across a retune

Status: resolved, 2026-12-27
Raised 2026-12-27, comparing the browser with the window before the window goes
(ADR-0027). The window has it; the browser does not.

A row is levels against frequency, so after a retune the old rows are still true
of the part of the band both tunings cover. The window slides them
(`sdr_dsp_retune_bin_shift()`, `sdr_dsp_shift_row()`); `web/lib/freqchart.js`
clears them, so each press of the SRD arrows starts from black.

## Comments

2026-12-27: the two functions left with the window. They and their checks are in
tag v0.69.0.

2026-12-27, 0.71.0: Not by sliding: each row keeps the frequencies it was measured over, so nothing
needs shifting and a zoom reads the same rows. Seen live on the B210, SRD
433.9 to 434.9 MHz and ADS-B 1090.0 to 1089.7.
