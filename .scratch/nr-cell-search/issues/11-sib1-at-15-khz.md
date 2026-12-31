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
| 760.95 | 144 | 25 of 25 | 0 | 0 | |
| 760.95 | 146 | 18 of 25 | 0 | 0 | |

- Each names band 28 itself. With the tuned frequency given wrong none of the
  same messages of cells 190 and 191 passes its parity.
- Live, three scans of band 28 of three read 190, 191 and 59. One of band 1
  read 913 at 2155.35 MHz as 268-06, naming band 1.
- On air the control sets were 6 and 7. The other shapes are checked with
  planted signals and against the other implementation only.

## Not done

- A block at one spacing with SIB1 at the other. None has been met here. Such a
  cell is not asked, and says `unasked` and "sent at a spacing not read".
- 144 and 146 say they have a SIB1 and are barred. No message for one was heard
  in 2 s, at their control set 2. Whether they send none or it is missed is not
  settled: the reference signal there was too seldom heard to tell.
- Bands 3 and 7 had no 5G cell here to try.
