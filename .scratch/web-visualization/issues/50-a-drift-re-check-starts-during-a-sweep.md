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
started 0.1 s after it.

And in a second run, one due partway through each of the rest. Every one ran to
its end first, with the check starting within 0.1 s of it, except that the log
does not say when a measurement ends: that one is known from its five blocks
and its "Measured" line.

| walk | held the check off for |
|---|---|
| LTE scan, band 20 | 107 s |
| confirmation pass, 24 targets | 54 s |
| FM scan | 30 s |
| GSM scan | 9 s |
| a candidate being measured | 2 s |

Each was given back the tuning it had, the LTE view its 1.92 MS/s included. A
check that cannot return the receiver has not been seen live: the tuner would
have to refuse at that moment.
