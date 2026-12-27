# 33 - Applying a PPM during a drift re-check strands the receiver

Status: resolved, 2026-12-27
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

**2026-12-27, 0.71.1.** Reproduced in `check-settings-apply` with the real
re-check, lease and retune transaction. Three ways in, not two: turning the
re-check off in Settings stranded the receiver as well, because
`update_drift_check()` returns early once `auto_drift` is off.

`drift_check_end()` gives the receiver back and leaves the indicator as it was.
`settings_apply()` and `restore_correction()` call it before they retune, and
moving to a site with another correction now greys the indicator.

The same fault, found by reading and fixed with it: any command that moved the
receiver during a re-check. Changing view left the old view's claim stuck, and a
`tune` was undone when the check ended. The Viewer now ends the check before
those commands; `viewer_command_moves_receiver()` says which they are.

A re-check that ends by itself and cannot return the receiver keeps its claim
and tries again, where it used to go idle and strand the view. The indicator's
"checked N s ago" counts only checks that reached a verdict.

Not seen live: a re-check comes five minutes after an FCCH lock. Ticket 50 was
the other half, a re-check that starts during a sweep.
