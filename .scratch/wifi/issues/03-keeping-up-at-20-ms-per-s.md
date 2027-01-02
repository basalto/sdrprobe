# 03 - Keeping up at 20 MS/s

Status: resolved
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

## Comments

**2027-01-02.** One thread is enough here, so there is no other.

On the B210, 20 s on each channel, the whole process:

| channel | frames read | networks | devices | skipped | CPU |
|---|---|---|---|---|---|
| 1 | 1916 | 9 | 36 | 0 | 11.4 s |
| 6 | 1016 | 9 | 17 | 0 | 12.3 s |
| 11 | 2216 | 18 | 23 | 0 | 12.3 s |

`make bench-dsp`, i5-8265U: a block of quiet air is 1.77 ms of its 6.55. A frame
of 1000 octets is 1.08 ms at 6 Mb/s, 0.68 at 24, 0.58 at 54, 0.87 at 1 and 2.57
at 11. **At 54 and 11 that is about three times as long as the frame lasts**, so
a channel filled with fast frames would outrun one thread, and the share passed
by would say so. None of the three here is near it.

- `src/runtime/wifi_listen.c` reads the ring by position. More than 0.25 s
  behind, it goes to the newest and counts what it passed by.
- The ring keeps 30 s whatever the rate, which at 20 MS/s is 2.4 GB. Not changed
  here.
- A frame followed by a stronger one in 802.11b measured its noise wrong:
  `learn_level()`.
