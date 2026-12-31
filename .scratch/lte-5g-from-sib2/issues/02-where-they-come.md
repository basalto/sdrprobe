# 02 -- A message that may be in any subframe

Status: resolved
Blocked by: 01

SIB1 is in subframe 5, beside the synchronisation signals. The others are in a
window that SIB1 gives, in any of its subframes. So the reader has to know which
of 80 subframes it is looking at.

SIB1's own redundancy version says which of eight frames it was in, and from
there the samples are counted (`struct lte_si_clock`). Three things went wrong on
a recording of 2660 MHz at 30.72 MS/s before they were read reliably:

- A block is 4.27 ms, and many hold no primary sequence. A false peak moved the
  subframes. The sequence now only corrects the count, by up to 8 narrow samples.
- The carrier has two cells taking turns, and each change forgot the count. It
  is kept for each cell.
- **640 ms is 150 blocks to the sample**, so a message cut by the end of a block
  is cut every time. The two parts are joined, which takes two blocks in a row.

## Two blocks in a row, live

A block costs about 7 ms of spectrum and statistics and lasts 4.27, so live they
hardly ever came. A band 7 scan on 2026-12-31 missed cell 36's SIB24 for the
whole 4 s; a recording of the same carrier, every block read, gave it at once.

While the rate is borrowed every block's samples are still converted, and a
spectrum is taken only every 65 ms. Cell 36 in the live view, five runs each,
seconds from borrowing the rate:

| | SIB1 | and SIB24 |
| --- | --- | --- |
| a spectrum of every block | 0.034 0.040 0.046 0.244 0.885 | 0.19 0.58 0.61 1.26 2.26 |
| one every 65 ms | 0.010 0.011 0.024 0.026 0.033 | 0.17 0.18 0.30 0.32 0.48 |

## What the cells here say

Band 7, at one place, 2026-12-31:

| PCI | operator | 5G | SIB24 |
| --- | --- | --- | --- |
| 59, 158 | 268-01 | offered | not sent |
| 285, 419 | 268-02 | not indicated | not sent |
| 190, 191 | 268-03 | offered | 3620.64 and 783.75 MHz |
| 36 | 268-06 | offered | 3727.20 MHz |

3620.64 and 3727.20 MHz are where the 5G scan found these two operators' cells
by itself. Band 20's 59 and 156 say 5G is offered and send no SIB24.
