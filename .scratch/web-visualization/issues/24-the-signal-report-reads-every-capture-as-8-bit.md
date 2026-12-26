# 24 - The signal report reads every capture as 8-bit

Status: resolved, 2026-12-26
Raised 2026-12-26, comparing the window's controls with the browser's.

## The fault

`run_signal_report()` (`src/gui/overlay_signal_report.c`) converts its ring
buffer snapshot with a profile built on the spot:
`device_profile_rtlsdr("probe", DEVICE_TUNER_R820T, NULL, 0)`. That is unsigned
8-bit, 2 bytes per pair. The snapshot carries its own `format`,
`bytes_per_pair` and `full_scale`, and the first two are ignored, so a 16-bit
receiver such as the B210 should have its samples misread and still get a
confident report. Found by reading and **not yet reproduced**.

The window has this today; it is here because ticket 25 would carry it to the
browser. Fix it by converting with the snapshot's own container.
`build/testfiles16/` holds the same signals in both containers.

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [x] A check fails before the fix: one signal in 8- and 16-bit containers gives one report.
- [x] No receiver profile is invented in the report path.
- [x] The conversion and analysis step is callable without a window, ready for ticket 25.

## Comments

**2026-12-26, resolved.** Reproduced first: the bare 75 MHz carrier reports
46.8 dB and "Bare carrier" from 8 bits, and 0.5 dB and "No standing carrier"
from the same samples in 16. `signal_analysis_snapshot()`
(`src/runtime/signal_analysis.c`) now converts in the snapshot's own container
and needs no window, which is the entry point for ticket 25.
`check-signal-analysis` puts four captures through the ring in both containers
and compares every figure exactly.

**The snapshot itself was wrong too.** The window started its worker with its
own copy of `start_acquisition()`, which never configured the ring. Until the
first retune the ring therefore said unsigned 8-bit at 0 Hz, for any receiver
or capture, so Save Signal's sidecar was wrong as well. The window now calls
`start_acquisition()`. No check covers this, since it needs a window; it was
measured in the running window, unretuned, on `gsm_arfcn_69` in 16 bits: 2
bytes a pair at 0 Hz before, 4 at 948.4 MHz after. Not tried on the B210.

A report that cannot be made now says so instead of doing nothing. Ticket 38
is what this turned up and did not fix.
