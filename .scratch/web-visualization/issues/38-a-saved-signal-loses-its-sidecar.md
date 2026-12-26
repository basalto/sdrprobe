# 38 - A saved signal loses its sidecar

Status: needs-triage
Raised 2026-12-26, from ticket 24. Found by reading, not reproduced.

`iq_snapshot_save()` (`src/core/iq_ring.c`) writes the sidecar of `x.bin` as
`x.bin.json`. Every reader looks for `x.json`, by `capture_sidecar_path()`
(`src/core/capture_sidecar.h`), and a missing sidecar means the 8-bit house
convention. So a signal saved from a 16-bit receiver should be read back as
8-bit, with nothing said. `check-iq-ring` pins the wrong name.

Settle it before ticket 25 carries Save Signal to the browser.

## Comments
