# 42 - One table of screens

Status: resolved

## What to build

`--view`, the `view` command, `receiver_state.screen` and a recording's label each
had a list. The last had no FM, TETRA or SRD: a recording asked for with
`web --record-seconds --view fm` and no `--technology` was labelled "raw".

## Comments

Done in 0.99.2: `enum screen` and its table in `runtime/screen.h`, and
`enum decode_kind` with them. `enum start_view` and `enum viewer_screen` are gone.

- `--technology` keeps its own list in `options.c`: it has `raw`, and refuses
  `nr`, which is asked for with `--nr-scan`.
