# 50 - A drift re-check starts during a sweep or a scan

Status: needs-triage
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
