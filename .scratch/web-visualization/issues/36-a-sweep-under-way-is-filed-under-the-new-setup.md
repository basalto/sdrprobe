# 36 - A sweep under way is filed under the new setup

Status: resolved, 2026-12-27
Raised 2026-12-26, from the review of ticket 32. Found by reading, not
reproduced.

Changing the site or antenna during a watch neither restarts nor discards the
sweep in progress. When it ends it is folded into the history of the setup in
hand, so steps heard through the old antenna are filed under the new one,
which ADR-0022 exists to prevent. A confirmation pass does the same with its
remaining targets, and a change of site may also change the PPM partway.

Before ticket 32 the whole sweep went to the old setup's file, which was wrong
in the other direction. Restarting the sweep on a change looks right; it needs
the caller's clock, which `survey_commit_installation()` is not given.

## Comments

**2026-12-27, 0.71.1.** Reproduced in `check-survey-installation`, and seen
fixed live on a B210: the antenna changed at 100.0 MHz of a band II watch and
the receiver went back to 88.8.

- A sweep under way starts again, watching or not, after the correction moves.
- A confirmation pass is given up: its targets are claims about the old history.
- Naming a site where there was none is not a change, and keeps the sweep,
  unless the correction moves with it.
- With Calibration open over the sweep, the sweep is emptied at once and the
  receiver is left to the measurement; the walk starts when it closes.
- A correction that moves for any reason (Apply, a claim) starts the survey
  over too, and so does a candidate being measured.

Left as it was: a sweep already *finished* when the setup changes is saved under
the setup in the fields. Sweeping first and naming the place afterwards is how
Save is used, and the two cannot be told apart.
