# 37 - One measurement of an LTE cell

Status: resolved

## What to build

`lte_session` and `lte_chain_analysis` choose their cells differently, which
ticket 14 decided to keep (its phase 5). What each then measured of a cell was
written out twice as well, and only the session allowed for another cell on the
same reference positions. One module for that part, and the two walks kept.

## Comments

Done in 0.95.8: `src/tech/lte_measure.{c,h}`.

- **They did disagree.** Over `lte_b7_two_cells.bin`, where 59 and 158 share
  their positions, the levels were up to 3.24 dB apart. They are now within
  0.1 dB in every block where both know both cells, which
  `check-lte-chain-analysis` holds.
- `--lte-chain` therefore prints another RSRP, RSRQ and SINR for such a cell, and
  for a neighbour. Elsewhere its numbers are as they were.
- **It allows only for a cell it has read itself.** On the B210 at 2640 MHz the
  walk named 158 in none of about 160 blocks, before and after, so nothing was
  corrected there.
- Taking the stronger cell out, as the view does once a second, would find it.
  Not done: it makes a block's search about 75 ms where a block lasts 68, and
  this walk reports every block. The LTE view and the band scan have that.
