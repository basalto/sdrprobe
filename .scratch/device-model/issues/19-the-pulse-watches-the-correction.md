# The GPS's pulse watches the correction in force

Status: resolved
Raised 2026-12-28, from ticket 17.

The drift re-check retunes the receiver to a GSM channel, so it is opt-in and
runs every five minutes. The pulse measures the crystal with no retune, so it
can check all the time. ADR-0006's rule stands: a drift is reported, never
corrected.

## Comments

**2026-12-28, resolved.** The clock is already looked at every five seconds
for the line under the tabs; each look is one reading of the crystal, and the
median of the last minute is compared with the correction in force. No extra
reads of the device. ADR-0006 is amended, because green no longer means GSM
alone.

On the B210, 45 s each: at -4 ppm, -0.37 left and good after the third reading;
at +5, 8.63 off and drift. No retunes and no slow blocks. A crystal that really
drifts, and a fix lost and regained on the board, were not tried;
`check-settings-apply` drives both.
