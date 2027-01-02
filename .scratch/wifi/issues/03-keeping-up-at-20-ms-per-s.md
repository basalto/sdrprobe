# 03 - Keeping up at 20 MS/s

Status: ready-for-agent
Blocked by: 01

**Measure before building the tab.** A sample block is 6.55 ms at this rate,
ten times shorter than at 2 MS/s, and a frame can last over 5 ms.

## What to do

- Measure on the B210, on the busiest channel here: time in the detector on
  quiet air, and time in each frame by rate. `bench-dsp` gets a line for it.
- Frames cross block edges, so samples come from the I/Q ring by position, as
  5G's looks do (ADR-0002, as amended), and each is looked at once.
- Take the spectrum less often while this runs, as is done for the whole-cell
  LTE rate.
- When it falls behind, skip to the newest samples and **count the time skipped**.
  The tab and the report say it as a share. A skip may not look like quiet air.
- If one thread is not enough, say so here with the numbers before adding
  another.

## Checks

- A frame across a block edge, and across the ring's wrap, is read once.
- A consumer made slow: what is skipped is counted, and nothing is read twice.
- A recording gives the same answer in blocks of any size.
