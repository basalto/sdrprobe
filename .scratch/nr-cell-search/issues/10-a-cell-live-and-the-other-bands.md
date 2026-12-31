# A 5G cell live, and the bands under 3 GHz

Status: done

Asked for on 2026-12-31: details and charts on the 5G tab as the LTE tab has
them, saying whether a cell's offset means there is a SIB1. The operator chose
to have it live and with the other bands.

## What it does

- Bands 1, 3, 7 and 28 at 15 kHz and 7.68 MS/s, 38 and 78 at 30 kHz and 15.36,
  in the page and in `--nr-scan`. The raster and the bands' ranges are 38.104's
  tables 5.4.3.1-1 and 5.4.3.3-1. Band 38's other list, ten places at 15 kHz,
  is not looked for.
- Between scans the receiver stays on one cell and looks at it twice a second:
  offset, both sequences, level, signal to noise and broadcasts read, each now
  and over the run, and five charts.
- A sentence says whether the block points to a SIB1, from its subcarrier
  offset, and where one is when the offset says so (38.213 section 13).

## Measured

- Live on the B210, home-sala-estar: band 28 has 930, 144 and 146 at 760.95
  MHz, 59 at 772.85, 402 and 190 at 783.75; band 1 has 913 at 2155.35; band 38
  has 285 and 419 at 2605.45. Only 930, 285 and 419 say they have no SIB1.
- One look at one cell takes the serve loop about 40 ms at 15 kHz.
- The level against what was planted is within 0.6 dB and the signal to noise
  within 1, at 2 and at 7 dB.
- Cell 402 at 3620.64 MHz read -74 or -86 dBFS by where a look began. Its block
  0 is at the first and block 1 at the second, and a look is at whichever
  correlates best, which is not the louder one. The page says which the current
  numbers are of; its least, mean and most are over every block heard.

## Not done

- SIB1 at 15 kHz, and so the operators of those bands. Those cells say `unasked`
  in the report and "not read at 15 kHz yet" on the page.
