# 03 - Hold a cell's identity and timing between blocks

Status: resolved 2026-12-29, v0.81.0

Split from ticket 02. The search starts over in every block and times a cell
from one half-frame. On `testfiles/lte_b8_three_cells.bin`'s carrier it named
PCI 330 in 15 of 44 blocks, and 330 was there in all of them.

## What was built

`src/tech/lte_hold.{c,h}`: a cell is found again at the place it has to be when

1. its own broadcast has been read: one read is worth eight more tries, and
   two that agree are worth 64 in a row without one, and
2. its secondary sequence, over every half-frame of *this* block, beats the
   other 167 by a factor of 1.2 (`lte_cell_measure_at()`).

**Neither alone is enough.** PCI 398 passes the second in all 44 blocks of the
3475 recording and has never read a broadcast.

The place is a count of samples, `acq.raw_first_pair`, that includes dropped
blocks and jumps at a retune.

The factor, over four recordings:

| | tries | best |
| --- | --- | --- |
| the cell itself, lowest seen | -- | 1.24 |
| a wrong frame timing | 5940 | under 1.2 |
| a wrong identity | 83 000 | 1.16, but for the carrier's own other cells |

## Offline, 44 blocks each

Blocks the session reported and read, without and with the hold:

| | without | with |
| --- | --- | --- |
| 3475, PCI 330 | 14 read of 14 | 37 read of 42 |
| 3625, PCI 402 | 24 of 24 | 41 of 41, on the build before the grace period |

## Live, v0.80.1 and this one alternated, 8 s runs

Blocks of about 110 whose broadcast read. USB 3 runs only: see below.

| EARFCN | PCI | v0.80.1 | v0.81.0 |
| --- | --- | --- | --- |
| 6200 | 28 | 0, 24 | 0, 114 |
| 6300 | 59 | 93, 73 | 101, 106 |
| 6300 | 156 | 33, 54 | 86, 105 |
| 6400 | 190 | 54, 13 | 100, 89 |
| 6400 | 402 | 56, 83 | 106, 103 |
| 1875 | 486 | 82 | 114 |
| 300 | 402 | 15 | 89 |
| 3150 | 191 | 44 | 81 |
| 3150 | 190 | 8 | 40 |
| 3350 | 210 | 4 | 9 |

Carriers with one strong cell (3475, 3625, 1300, 103, 500, 2950) read nearly
every block with both. At 1875 PCI 335 read 2 and 0.

(It is not luck: see ticket 04.) The first sighting is luck, so a second pair of runs on USB 3 gave 6200 112 of
112 on v0.80.1 as well. What holds up in both sets is the crowded carriers: 300
PCI 402 went 53, 43 to 103, 57, and 1500 PCI 402 12, 18 to 29, 31.

## What the review changed

- The walked cell of `--lte-chain` was the strongest correlation, and a held
  cell reported its correlation averaged over the block where the search gives
  its best half-frame. So PCI 330 lost its place to 398 and 394, which never
  read. A held cell reports the search's quantities now, and one that is
  believed is walked before one that is not: 21 blocks read of 44 became 37 on
  the 3475 recording, for 5 ms a block.
- A cell was given up for blocks in which nobody had tried it.
- Samples the receiver lost inside a block were not counted, so the cells after
  them were looked for in the wrong place. They are a break now, and a
  recording that has one says so in `short_blocks`.
- A second cell waiting for SIB1 lost the copies added up so far, at a rate
  that needed no borrowing.
- A SIB1 read whose stream has stopped is timed out by the session, in the LTE
  view as well as here.

## Left over

- The first sighting is still the search's. 6200 read nothing in 8 s in one run
  of each build, and the band scan, which does not use the hold, missed it.
- `--lte-chain` asks every cell of a carrier for its SIB1, and one that does not
  answer takes 4 s of the run.
- **The B210 left USB during the runs** (09:48, `LIBUSB_ERROR_NO_DEVICE`, which
  UHD turns into an abort) and came back on USB 2 until it was plugged in again.
  Runs from then are not in the table.
- A stream stopped during a SIB1 read then, and `--lte-chain` never ended. The
  timeout is checked against a stream that brings nothing; the stall itself has
  not happened again.
