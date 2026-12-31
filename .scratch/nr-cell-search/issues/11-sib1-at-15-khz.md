# SIB1 at 15 kHz

Status: done

Asked for on 2026-12-31: the operator, tracking area and cell identity of the
cells of bands 1, 3, 7 and 28, as at 30 kHz.

## What it does

- A cell whose block and SIB1 are both at 15 kHz is read like one at 30, in
  `--nr-scan`, on the 5G tab and by `make probe-nr-sib1`.
- One rate for both, 30.72 MS/s: three of the fifteen shapes the control channel
  may have at 15 kHz are 96 blocks, 17.28 MHz, which 15.36 does not hold.
- What differs from 30 kHz: a slot is a millisecond, the eighth symbol's prefix
  is longer as well as the first's, a cell sends in four directions and not
  eight, and the control set numbers are 38.213's table 13-1. That table was
  compared with srsRAN Project's, `pdcch_type0_css_coreset_config.cpp`.

## Measured

B210, home-sala-estar, 2 s at each frequency, in looks of 80 ms:

| MHz | cell | broadcast read | control message | SIB1 read | operator |
|---|---|---|---|---|---|
| 783.75 | 190 | 25 of 25 | 13 | 13 | 268-03 |
| 783.75 | 191 | 25 of 25 | 10 | 9 | 268-03 |
| 772.85 | 59 | 25 of 25 | 50 | 50 | 268-01 |
| 760.95 | 144 | 25 of 25 | 13 | 13 | 268-06 |
| 760.95 | 146 | 18 of 25 | 0 | 0 | |

- Each but 144, which names none, names band 28 itself. With the tuned frequency given wrong none of the
  same messages of cells 190 and 191 passes its parity.
- Live, three scans of band 28 of three read 190, 191 and 59. One of band 1
  read 913 at 2155.35 MHz as 268-06, naming band 1.
- On air the control sets were 6 and 7. The other shapes are checked with
  planted signals and against the other implementation only.

## Not done

- A block at one spacing with SIB1 at the other. None has been met here. Such a
  cell is not asked, and says `unasked` and "sent at a spacing not read".
- 146 sends SIB1 and it is not read. See the comment below.
- Bands 3 and 7 had no 5G cell here to try.

## Comments

**2026-12-31, why 144 and 146 said `unread`.** They send it, and it was missed.

- The shared channel's own reference signal, at symbols 2, 7 and 11, is in slot
  5 of every frame whose number divides by 16 and in no other even frame: for
  144 the fit averages 0.60 over 13 such frames and under 0.1 over the others,
  for 146 0.27 over 9 and 0.01. A wrong identity never fits. So
  each sends SIB1 once in 160 ms, without a repeat.
- The control message ahead of it takes symbols 0 and 1 of that slot. Something
  else is on symbol 1 in most frames, every 5 ms, 90 times as strong as 144.
  What it is was not looked into. The soft bits of both symbols were added up
  as they came, so that symbol was all there was.
- Now each symbol counts for one over its own level, in the soft bits and in
  the delay. In the recording 144 went from 0 messages to 13 and each SIB1
  read; in another an hour and a half later from 0 to 11. The counts for 190, 191, 402
  and 59 are the same with and without it, on the same samples.
- Live, four scans of band 28 of four read 144, as 268-06. It took up to 7 of
  the 8 looks, since a look of 80 ms holds one transmission at most.
- 146 is still not read. It is weaker than 144 and sends in the same slot, so
  144's message is over its own. Taking 144's out first, as `lte_remove` does
  for LTE, might do it. Not tried. It was not heard at all in those four scans.
- The shared channel's symbols are still added up as they come.
