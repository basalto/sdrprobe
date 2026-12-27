# 35 - The startup form forgets a site with no lock

Status: needs-triage
Raised 2026-12-26, from ticket 32. Found by reading, not reproduced.

`startup_commit()` (`src/gui/overlay_startup.c`) puts the form's site and
antenna into `app->config` and `app->installation`, then calls
`installation_commit()`. That writes only when `inst->dirty` is set, and only
recording or claiming a correction sets it. So a site named without a locked
calibration is used for the run and is not in the configuration at the next
start. Its `changed` flag looks as if it covers this and does not.

## Comments
