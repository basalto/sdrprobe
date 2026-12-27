# 47 - Keep the waterfall across a retune

Status: ready-for-agent
Raised 2026-12-27, comparing the browser with the window before the window goes
(ADR-0027). The window has it; the browser does not.

A row is levels against frequency, so after a retune the old rows are still true
of the part of the band both tunings cover. The window slides them
(`sdr_dsp_retune_bin_shift()`, `sdr_dsp_shift_row()`); `web/lib/freqchart.js`
clears them, so each press of the SRD arrows starts from black.

## Comments

2026-12-27: the two functions left with the window. They and their checks are in
tag v0.69.0.
