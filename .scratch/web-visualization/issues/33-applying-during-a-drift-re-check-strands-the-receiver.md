# 33 - Applying a PPM during a drift re-check strands the receiver

Status: needs-triage
Raised 2026-12-26, from the review of ticket 18. Found by reading, not
reproduced. Older than that ticket, which makes it reachable from a browser.

`update_drift_check()` borrows the receiver through `cal.drift_token` and
returns it when the check ends. A correction applied while one is under way
sets `drift_phase` to `DRIFT_IDLE` without returning it, in
`calibration_lock_applied()` and in `ppm_applied()`
(`src/runtime/settings_runtime.c`). The receiver stays on the calibration
ARFCN, and the decode view underneath is then refused its own return as out of
order.

## Comments

**2026-12-26, from ticket 32.** `restore_correction()` in
`src/runtime/survey_installation.c` also changes the PPM, and it
touches none of the drift state: moving to a site with another correction
leaves `gsm_valid` set and the indicator green for the old one. Whatever ends a
re-check properly should be called from there too.
