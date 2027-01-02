# GSM calibration-health indicator with interrupting drift re-check

## Status

accepted; amended 2026-12-27 by ADR-0029, and 2026-12-28

## Context and decision

A top-right circle on the base views shows whether the applied PPM correction is
backed by a GSM calibration: **grey** (never GSM-calibrated, or the PPM was
changed manually), **green** (the applied PPM came from a stable FCCH-tone lock),
**red** (a periodic re-check found drift), **amber** (a re-check is running).

Crystal error is thermal and drifts over time, but in normal use the receiver is
tuned wherever the operator set it (e.g. 1090 MHz), *not* on a GSM channel — so
drift cannot be observed passively. We decided the periodic check will
**briefly retune the receiver to the calibrated ARFCN, measure the FCCH
residual, then retune back** (`update_drift_check` in `src/app/sdrprobe.c`).

## Considered options

- **Passive / opportunistic** (only re-check when the receiver already happens
  to be on the GSM channel) — rejected: it would never detect drift while the
  operator is parked on another frequency, which is the normal case.
- **A background/second receiver stream** — not possible: librtlsdr gives one
  process a single tuner.

## Consequences

- The re-check **interrupts the live view for a few seconds** each cycle (retune
  + settle + measure + retune back). To keep that acceptable it is **opt-in**
  (Settings → "Auto GSM drift check", default off) and **infrequent**
  (`DRIFT_CHECK_INTERVAL_SECONDS = 300`), and the amber state plus a banner make
  the interruption explicit.
- Drift is only **reported**, never auto-applied: exceeding
  `DRIFT_MAX_PPM = 2.0` turns the circle red and raises a HUD banner and a
  stderr line; the operator recalibrates.
- Green requires an **FCCH-backed** lock specifically (a centroid-only apply
  stays grey), and any manual PPM change in Settings invalidates it, so the
  green light always means "this correction was verified against a GSM tone".
- The check reuses the calibration primitives (`retune_receiver`,
  `gsm_fcch_detect`, `robust_center_spread`) and runs only in the base views
  while no calibration/scan/settings overlay owns the tuning.

## Amendment, 2026-12-27 -- where it is shown

The circle is the browser's receiver bar now, and "Auto GSM drift check" is a
box in its Settings. What each colour means, and when the re-check runs, are
unchanged. The code is `update_drift_check()` in `src/runtime/drift_check.c`.

A walk that owns the tuning is a survey sweep, a confirmation pass, a candidate
being measured, or a band scan; the check waits for it, as it does for a
recording. So it does for SIB1 being read at a borrowed rate. Each answers
through its claim on the receiver (`receiver_busy()`). A watch never ends, so there it runs between two sweeps, and the
next one starts when the receiver is back.

## Amendment, 2026-12-28 -- a GPS's pulse checks it too

"Drift cannot be observed passively" holds for a reference on the air. A GPS's
pulse is timed on the receiver's own clock, so it measures the crystal wherever
the receiver is tuned (`update_pulse_drift()`). It interrupts nothing, so none
of what made the re-check opt-in and infrequent applies: it runs whenever a GPS
with a fix sends its pulse, and the GSM re-check waits while it does.

Green no longer requires an FCCH-backed lock. It means the correction in force
was measured in this run, by GSM, LTE or the pulse, or that the pulse agrees
with it to within `DRIFT_MAX_PPM`; red, that a check found it further out. The
pulse judges a typed or restored correction as it does a measured one, and a
correction of zero that nothing measured not at all. A changed correction still
goes grey until something has checked it, and a drift is still only reported.
