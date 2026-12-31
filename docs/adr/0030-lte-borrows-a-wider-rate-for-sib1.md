# LTE borrows a wider rate to read System Information Block 1

## Status

accepted, amends ADR-0014

## Context and decision

ADR-0014 runs LTE at 1.92 MS/s and refuses anything else. That sees six
resource blocks, which is enough for the synchronisation signals and the
Master Information Block and for nothing above them: SIB1 is located by a
control region spread over the cell's whole width. ADR-0014 called that out of
reach, which was true of an RTL-SDR and is not true of a B210.

**LTE still starts, scans and calibrates at 1.92 MS/s. Once a Master
Information Block has said how wide the cell is, and if the receiver reaches
it, LTE borrows the smallest 1.92 x 2^n MS/s that covers the cell, reads SIB1,
and gives the rate back** -- on a CRC-passed read or at a time limit. It reads
again only when the cell changes or somebody asks.

*Amended 2026-12-30:* a band scan still sweeps and confirms at 1.92 MS/s, and
then borrows once for each cell it found.

| cell | subcarriers | rate |
| --- | --- | --- |
| 6 blocks | 72 | 1.92 MS/s, nothing to borrow |
| 15 | 180 | 3.84 |
| 25 | 300 | 7.68 |
| 50, 75 | 600, 900 | 15.36 |
| 100 | 1200 | 30.72 |

## Considered options

- **Always wide when the receiver can.** No retune in the middle of a decode,
  but a sample block at 15.36 MS/s is 8.5 ms against 68.3 at 1.92, so every
  live LTE measurement would have to work on less than one frame.
- **Stay wide after the read.** The same cost, to decode again a message that
  has not changed.
- **Only when asked.** The operator would never appear by itself, as it does
  for GSM.

## Consequences

- **Every rate is a power of two times 1.92**, so the existing chain reads a
  wide block through a decimated copy, and no fractional resampler appears.
- **A SIB1 attempt fits in one sample block, so ADR-0002 stands.** SIB1 is in
  subframe 5, which carries both synchronisation signals, so the block that
  holds it locates it. A cell too weak to read from one block is read from
  several, added up by when each was on air rather than by counting blocks, so
  dropped ones cost time and not the answer. A block has to hold that whole subframe of an even
  frame: about 38% do at 15.36 MS/s and 16% at 30.72.
- **Live LTE measurements pause while the rate is borrowed**, and the view has
  to say so rather than look stalled.
- **A wide capture is read without any retune**, taking its cell and its
  bandwidth from its own decimated copy, joining blocks at 30.72 MS/s where
  one is too short to hold a cell search. That is what lets a check reach the
  whole path without a receiver (ADR-0012).
- **An RTL-SDR reads SIB1 only from a six-block cell.** For any other the view
  says the receiver cannot sample wide enough, which is a different sentence
  from "nothing decoded".
- **30.72 MS/s streams, with losses.** Three two-second recordings lost samples
  about twelve times a second on the B210 and still read a 50-block cell's SIB1
  in 16 to 17% of blocks. 15.36 loses next to nothing. Four 100-block cells at
  this site are read live at this rate, in bands 3 and 7
  (`.scratch/lte-sib1/issues/08-*`). An earlier version of this said none had
  been found here, and nobody had looked: the scan refused those bands.
  *Amended 2026-12-30:* those losses were ours and not the bus's. With 1024 USB
  buffers instead of UHD's 16, five recordings in a row lost nothing
  (`.scratch/nr-cell-search/issues/05-*`). The figures above are from before.
- **The time limit is 4 s**, measured over 729 live reads
  (`.scratch/lte-sib1/issues/06-borrowing-the-rate.md`). With nothing borrowed
  it is 4 s of signal, since a recording can be read at any speed.
- *Amended 2026-12-31:* **the same excursion goes on for what the cell says about
  5G**, in System Information Block 2 and, only when SIB1 lists it, 24. The 4 s
  are for all of it. The pause grows by 50 to 80 ms where SIB2 comes every
  80 ms, and SIB24 may take its whole period, 640 ms on a cell here. These come
  in any subframe, so where they are is counted in samples from the SIB1 that
  read (`.scratch/lte-5g-from-sib2/`).
