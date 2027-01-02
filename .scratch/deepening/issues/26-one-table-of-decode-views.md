# 26 - One table of decode views

Status: resolved

## What to build

What enters, leaves and runs each decode view was about thirty conditions in
`set_tab()`, `set_decode()`, `frame_advance()` and the `view` command. FM's
missing leave (ticket 23) did not show in any of them. One row for each view,
where a gap is an empty cell, and a check that calls the real tab switch.

The table must not need a flag for each way the views differ, or it is no better
than the conditions.

## Comments

Done in 0.94.5, and nothing it does changed: `src/runtime/decode_view.{c,h}`.

- **One flag was needed**, `under_calibration`, and only FM has it: a station
  goes on being heard with a calibration open. That some views run with a block
  and others on every pass is which of two columns is filled.
- TETRA has no enter and no leave because it has no frequency of its own.
- `check-scripted-runs` was given every pair of views before the code moved, and
  passed then too. With SRD's leave taken out of the table, 26 of its checks fail.
- Every view opened in turn on the B210, old against new: the same 128 lines of
  debug log, but for which station the FM scan heard first.
- Going back to FM from a calibration that cut its scan short was the `view`
  command's own line. It is in `show_decode()` now, where the check asks it.
- The names are in `decode_kind_name()` for what reads them back. What parses
  one still has its own list: `viewer_screens[]`, and `--view` and
  `--technology` in `options.c`. So a new view is a row here and a name there.
