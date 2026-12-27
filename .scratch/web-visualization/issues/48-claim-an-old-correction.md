# 48 - Claim an old correction from the browser

Status: resolved, 2026-12-27
Raised 2026-12-27, comparing the browser with the window before the window goes
(ADR-0027). The window has it; the browser does not.

A correction saved before ADR-0022 names no receiver, and is kept but not applied.
The window offers it ("Claim N PPM"). From the browser it takes stopping the
server and starting it with `--claim-calibration`.

## Comments

2026-12-27, 0.71.0: `calibrate claim`, and a button on Calibration that is there only when there is
one to take. It applies the correction as well as saving it, which the window did
only at the next start. Not seen live: the receivers here have none to claim.
