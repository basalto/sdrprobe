# 28 - One switch between a view's waterfall and its charts

Status: resolved

## What to build

Seven views each had their own `showCharts()`, 15 to 22 lines and mostly the
same. 5G's alone blanked its charts when the cell changed. Move the switch to
`web/lib/chartswitch.js`; a view keeps its lists of streams, what else it shows,
and how each chart is drawn with nothing in it.

## Comments

Done in 0.95.1.

- **Six of the seven kept the old chart**, seen in `check-web-layout` before the
  change: 5G passed, the others failed. GSM, TETRA, FM and LTE now blank theirs
  on another channel, tuning or cell, and every view when its charts are opened.
- ADS-B and SRD do not on a retune. Theirs are of the last frame heard, which
  the program goes on sending, so a blank would last a quarter of a second.
- **LTE needed the program too.** A band scan, or another band, dropped the cell
  and kept what its charts are drawn from, which would have been sent again until
  the scan ended. `drop_cell()` in `lte_runtime.c`; `check-lte-whose` failed
  without it.
- The switch calls `subscribeToActiveView()`, which nothing else in `web/lib/`
  does. The `web-view` skill's rule names the exception.

Left open: after a plain retune to a channel with no LTE cell, the session keeps
the last cell, with its age, until another is found. Read, not run.
