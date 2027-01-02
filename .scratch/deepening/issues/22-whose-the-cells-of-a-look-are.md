# 22 - Whose the cells of a 5G look are, in tech

Status: resolved

## What to build

The order in which a look's cells are asked for SIB1 — read, take out, ask
again — needs the samples and the cell list and nothing of the program. It was
private to `nr_runtime.c`, so it was checked only against planted answers, and
the probe had its own. Move it to `src/tech/`, where recordings can be asked.

## Comments

Done in 0.94.2: `nr_whose()`. It returns what was asked of which cell, and
`nr_runtime.c` writes that to the debug log.

- `check-nr-whose` runs it over four recordings. Cell 146 under 144 is the one
  that matters: asked with 146 first, it reads only on the second asking.
  `check-nr-view` is as it was, now linked against the same function.
- `--nr-scan` over four recordings prints and logs the same as before.
- **The probe keeps its own order.** It prints every place, reads what has read
  already and adds up by identity over the whole recording. Serving that would
  have taken a mode for each, for a tool that exists to show what the scan does
  not.
