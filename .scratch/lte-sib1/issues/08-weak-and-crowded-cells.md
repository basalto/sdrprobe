# 08 -- The 20 MHz cells that would not read

Status: resolved
Blocked by: 06

Live at 30.72 MS/s two of four 20 MHz cells read SIB1 at once, one took up to
0.6 s, and EARFCN 1500 timed out at 4 s in 7 of 7 runs at gains 38 to 45. The
plan was to add up the repeats of a message: a cell sends the same block every
20 ms, in versions 0, 2, 3, 1 in turn.

## What was wrong with EARFCN 1500

Not weakness. Its control messages were found and every block failed its
parity, and adding the copies up did not help at all: still timing out. With a
copy that had read by itself as the known answer, each later copy could be
compared with what it should have held, symbol by symbol:

| copy | offset removed | agreement by symbol |
| --- | --- | --- |
| the one that read | -1103 Hz | 0.43 to 0.72, all of one sign |
| nine after it | -4287 to -4630 Hz | swinging between -0.5 and +0.5 |

A swing of sign across a subframe is a rotation, so the offset was 3.3 kHz out
in those copies. It was measured from the cyclic prefix, and **a cyclic prefix
belongs to every signal in the band**: beside a stronger cell on the same
channel it measures the stronger cell. It is taken from the wanted cell's own
reference signals now, from how far each turned between the two slots.

| live, 4 runs at each gain | gain 38 | 45 | 60 | 70 |
| --- | --- | --- | --- | --- |
| prefix, with copies added up | 0 | 1 | 1 | 1 |
| own references | 4 | 4 | 4 | 4 |

The slowest of those 16 reads took 0.18 s. The reach is 1 kHz either way,
where the prefix had 7.5, so it leans on the narrow search's own measurement.
`check-lte-sib1` puts a louder cell beside the wanted one; the prefix fails it.

**This is the third time a clean-looking statistic measured the wrong signal
here**, after the FCCH angle over 2 MHz and the PSS phase.

## What adding up is worth

A clean 15.36 MS/s recording of the band 20 cell with the gain turned down, 4 s
each. Reads in about 390 subframes, both columns with the offset fixed:

| gain index | alone | added up |
| --- | --- | --- |
| 5 | 6 | 72 |
| 2 | 0 | 43 |
| 0 | 1 | 40 |

No message differed from the cell's own. A recording at 30.72 MS/s cannot test
this: it has about 17 overflows a second of unknown length, so a place in the
file is not a time. Live blocks are stamped as they arrive instead
(`acq.raw_ended_at`). On EARFCN 1500 and 1700, 72% of 582 fell within 1 ms of
the 10 ms grid, and `LTE_SIB1_GRID_SECONDS` is that; the rest are false
detections or blocks with a hole in them, and are not added.

Live on that cell, four runs each, this against v0.78.0 -- so with the offset
and the smoothing as well:

| gain | v0.78.0 | now |
| --- | --- | --- |
| 5 | 1 of 4 | 4 of 4, in 0.15 to 0.39 s |
| 3 | 0 of 4 | 4 of 4, in 0.04 to 0.71 s |

On EARFCN 1300, let run without stopping, the versions followed 0, 2, 3, 1 by
frame number in every one of about fifty copies that read alone.

## Smoothing the channel

References are 45 kHz apart; the estimate is a Gaussian over them about the
mean delay. Reads added up on the three weak recordings, then alone on three
20 MHz ones:

| width, in references | gain 5 | 2 | 0 | 20 MHz |
| --- | --- | --- | --- | --- |
| 0.4 | 33 | 18 | 13 | 93, 95, 93 |
| 1 | 55 | 30 | 25 | 93, 95, 94 |
| **2** | 72 | 43 | 40 | 93, 95, 94 |
| 3 | 79 | 47 | 46 | 93, 95, 94 |
| 4 | 81 | 48 | 46 | 93, 95, 94 |
| 6 | 84 | 51 | 50 | 93, 95, 94 |
| 8 | 82 | 51 | 49 | 93, 95, 94 |

**These recordings do not show the wide end**, because none of the channels is
dispersive enough. That end is arithmetic: two equal paths 3 us apart keep 0.70
of their size at 2 and 0.24 at 4. So 2 gives up a sixth of the weakest reads
for a channel nobody has recorded here, and would be worth revisiting with one.

## Built and taken out

Each was worth something while the offset was wrong and nothing after:

- Adding up the control message's soft bits: 72, 46, 42 with and without.
- Trying all three control region sizes: the same.
- Finding the region by correlating with the known message: 46 and 42 against
  44 and 40, for about 90 lines.

## The scan

`--lte-scan` took bands 8, 20 and 28 only, a dongle's reach written into the
command line. It takes any band now and the receiver refuses what it cannot
reach. ADR-0030 said no 100-block cell had been found here; nobody had looked.

**Opening it found a hang.** A band nobody knows is refused as soon as the
receiver has started, and on the B210 the program then never ended. The stop
came before the SoapySDR worker had set its stream up, and the worker cleared
the stop flag on its way in. `soapy_stop()` now refuses until there is a stream
to stop, as librtlsdr's does, and the caller tries again. An interrupt in the
first moments of any run could have done the same. It was tried live.


## Comments

**2026-12-28.** Done, v0.79.0. `make check`: 22,275 checks in 101 suites, no
failures. A last live pass read EARFCN 1300, 1500 and 2950 in 6 of 6 runs each,
none taking more than 0.15 s, and the band 20 cell at gains 3 and 5 in 5 of 6,
from 5 to 13 copies; the sixth found no Master Information Block. **EARFCN 1700
was no longer there**: neither this build nor v0.78.0 found a cell on it, three
runs each. Its reads with the offset fixed are from two recordings, 94 and 95.

`--lte-scan 3` took 4 min 56 s and listed 1500, 1875 and 1297. The last is probably the
cell at 1300, three channels off, so a scan's channel is not always the centre
of a wide cell. 1700 was not in it.

**2026-12-28, after a review of the branch.** v0.80.0. What it found, fixed:

- A tuning of less than 50 kHz made during a read was undone when the rate went
  back. Any change of place is kept now.
- A receiver that refused to give the rate back as the LTE tab was left was
  never asked again, and the claim blocked the view's own return.
- With nothing borrowed there was no time limit, so a recording that never read
  said "not yet" for ever. It is 4 s of signal.
- A recording's time ran on across the loop, so copies could be added in the
  wrong version. It is the place in the recording, and going back starts over.
- A 30.72 MS/s recording was refused (ticket 05).
- An extended-cyclic-prefix cell gave no reason for having no answer.
- The stop above has a check: `src/runtime/stream_gate.h`,
  `check-device-backend`.

**2026-12-30 - a 30.72 MS/s recording can be unbroken now**, since 0.83.1 asks
for more USB buffers, so one could test the adding up after all. Not done.
