# 25 - Scan commands behind one gate

Status: resolved

## What to build

The page's scan commands are asked for in `decode_controls.c`, where a check can
refuse them, except the LTE one, which the serve loop's file starts itself. Move
it there. A bare `tune` belongs with them: it goes to the receiver whatever is
walking it.

The survey's, the calibration's and the settings' rules stay in
`viewer_session.c` and move when they are next touched. Moving the whole function
would only relocate it.

## Comments

Done in 0.94.5: `decode_lte_scan()` and `command_tune()`.

- `scan lte` from the Scope was refused only because of the sample rate, with a
  reason about the rate. At 1.92 MS/s nothing would have stopped it, and nothing
  steps an LTE scan from there. It says which view is not up now.
- On the B210, `tune` in the middle of a sweep answered yes and moved the
  receiver until the sweep's next step. It is refused now, and says to stop the
  sweep first. A cell being read for its SIB1 makes way instead, since nobody
  can be told to stop that.
- Still open: `sweep` has no such gate, so a script can start one from a screen
  that does not step it.
