# 50 - A drift re-check starts during a sweep or a scan

Status: resolved, 2026-12-27
Raised 2026-12-27, from ticket 33. Found by reading, not reproduced.

ADR-0006 says the re-check runs only while no scan owns the tuning.
`update_drift_check()` (`src/runtime/drift_check.c`) tests for Calibration,
Settings and a recording, and not for a survey sweep, a confirmation pass, or
the GSM, LTE and FM band scans. It would take the receiver partway through one:
the next step retunes it off the calibration channel, so the check finds no
tone, and when it ends it puts back a step the walk has left. A scan or pass
that finishes meanwhile cannot return its own claim.

Waiting, as it already does for a recording, looks right. A watch never ends,
though, so one left running would never be re-checked; between two sweeps of a
watch may be the place.

## Comments

**2026-12-27, 0.71.1.** Reproduced in `check-survey-installation`. The re-check
waits for a sweep, a confirmation pass, a candidate being measured, and the GSM,
LTE and FM scans. In a watch it runs between two sweeps, and the survey stands
still until the receiver is back.

Seen live on a B210 the same day, twice, at 88-108 MHz. In a watch, a check due
during the 109th sweep started 5 ms after it ended, and the next sweep walked
every step. In a plain sweep with a 3 s dwell, one due about 25 s before the end
started 0.1 s after it. Not seen live: waiting for a confirmation pass, a
candidate being measured, or the GSM, LTE and FM scans, which only the check
covers.
