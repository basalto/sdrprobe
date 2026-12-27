# 38 - A saved signal loses its sidecar

Status: resolved, 2026-12-26
Raised 2026-12-26, from ticket 24. Found by reading; reproduced by
`check-iq-ring`.

`iq_snapshot_save()` (`src/core/iq_ring.c`) writes the sidecar of `x.bin` as
`x.bin.json`. Every reader looks for `x.json`, by `capture_sidecar_path()`
(`src/core/capture_sidecar.h`), and a missing sidecar means the 8-bit house
convention. So a signal saved from a 16-bit receiver should be read back as
8-bit, with nothing said. `check-iq-ring` pins the wrong name.

Settle it before ticket 25 carries Save Signal to the browser.

## Comments

**2026-12-26, resolved.** `iq_snapshot_save()` names its sidecar with
`capture_sidecar_path()`, the function the reader uses, and so does the
recorder in `acquisition.c`, which had a correct copy of the rule.
`check-iq-ring` saves a 16-bit slice and reads it back with
`capture_sidecar_read()`; before the fix that gave 8-bit at 127.5.

One claim above was wrong: the check did not pin the bad name. Its temporary
file had no `.bin` ending, the one case where both rules agree, so it never
reached the fault.

The SRD view's automatic saves to `captures/staging/` go through the same
function and were affected too. A `x.bin.json` already on disk is not looked
for: rename it to `x.json`. None were in `captures/` here.
