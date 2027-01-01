# 30 - A log that keeps its picked row

Status: resolved

## What to build

SRD, TETRA and ADS-B each had the same log: rows, marks down the waterfall by
age, and a picked row. 0.71.0 fixed ADS-B's picked row sliding and not
the other two's. One `createLog()` in `web/lib/log.js`.

## Comments

Done in 0.95.2.

- SRD's and TETRA's picked row was its place in the list, so each new row moved
  the pick to another transmission. It is the row itself now.
- **A click is of the row it was pressed on.** TETRA's newest row changes with
  every message, and the rows are written again when they do.
- A click on an SRD row still tunes to it and one on its mark still does not.
