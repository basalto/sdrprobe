# 06 - Two cells under one peak

Status: ready-for-human

PCI 59 at 2640 MHz (EARFCN 2950) was missed in some scans and not in others.

## Why

**Two cells there send the same primary sequence at the same instant.** PCI 59
and PCI 158 both have N_ID_2 = 2. Both are real: over 880 recorded blocks the
broadcast of 59 can be read in 871 and that of 158 in 870, where six other
identities, asked the same way, come to 5 between them. Four things followed:

- The search kept one identity for each primary sequence, so it could never
  name both.
- An identity has to beat its runner-up by a factor. When the two are level,
  each is the other's runner-up, and both were refused.
- A cell with next to no noise on it was refused by its own echo: it scores 0.95
  and the sequence most like it 0.75, which is under the factor.
- With two on the peak the extended cyclic prefix could score a little more than
  the normal one. The cell was named and then could not be read.

And the scan listed one cell for each carrier, whichever read first.

## What was done

- `sss_try()` can take the strongest identity's part out of the secondary
  sequence and looks at what is left. A second identity that clears its own
  runner-up there is a cell.
- One that does not clear its runner-up is still taken when three things agree:
  the primary sequence reads over 0.65 (`LTE_PSS_LITTLE_NOISE`), it clears what
  is left once both are taken out, and its own reference signals are there.
- The extended prefix has to be refused by the reference signals too, under the
  same 0.65.
- A scan that says whose each cell is looks at each carrier twenty times and
  lists every other identity whose broadcast reads twice. A calibration's scan
  does not.

## Measured

A block is 131072 pairs at 1.92 MS/s, 68 ms.

| recordings | blocks | read / named, before | after |
|---|---|---|---|
| 2640 MHz, 52 of them | 1144 | 567 / 969 | 1139 / 1143 |
| the other LTE ones | 834 | 797 / 818 | 799 / 825 |
| no LTE in them | 473 | 0 / 0 | 0 / 0 |

It costs about 1 to 2 ms a block more, on 25.

**The reference signals are not enough alone.** With only them behind an
identity that had not cleared its runner-up, 159 of the 473 blocks without LTE
named a cell. With what is left as well it was 2, and with the 0.65 none. The
0.65 is flat from 0.65 to 0.75 and loses cells from 0.80 up.

Looks needed for both to have read twice, over 36 windows: five found both in
67%, ten in 91%, twenty in all.

**Live**, three band 7 scans on 2026-12-30: 59 listed with its operator in all
three. 158 was listed in two, without its operator in either, and not in the
third. An earlier version of the search, hours before with the two level, read
both as 268-01 in two scans of three. Eight recordings made just after, with 158 by then the weaker of the two:
59 read in 176 blocks of 176, and 158 in 91 of the 156 where it can be.

`testfiles/lte_b7_two_cells.bin` is 22 blocks of it. The old search named 59 in
12 of them; `check-lte-chain-analysis` wants all 22.

## Not done

- The weaker of two on one peak, missed in about four blocks of ten and often
  without its SIB1: done in 0.87.2, below.
- Three cells on one primary sequence, or two at different instants.
- The search still names a false identity now and then, 51 and 55 at 2640 MHz
  mostly. None ever reads, so no scan lists one.

## The weaker of the two (0.87.2, 2026-12-30)

59 and 158 share more than the primary sequence. Their identities are equal
modulo 3, so with two antenna ports their reference signals are on the same
subcarriers too, and both send SIB1 at the same time. When 158 is the weaker,
its channel and its frequency are measured mostly from 59.

**So 59 is read first and taken out.** Once its broadcast has been read, what it
sends is known.

- `lte_cells_read()` takes out the synchronisation signals, the reference signals
  around the broadcast channel, and the broadcast, and searches again, once. A
  cell found only there is reported only if it reads. The scan's twenty looks and
  its last pass use it.
- `lte_sib1_find()` is told which other cells are on the carrier. The strongest,
  by the power of its references, is read and its format indicator, control
  message, SIB1 and references go out of the grid. If it does not read, the
  subframe is read as it was before. Until the review it was taken for granted
  that it keeps the same time, and one half a frame out hid a cell that read.

| | before | after |
|---|---|---|
| 158 read, three recordings with it far the weaker, blocks | 0 of 132 | 132 |
| 158 read, `lte_b7_two_cells.bin`, blocks | 10 of 22 | 22 |
| 158's SIB1, one-second looks in three wide recordings | 0 of 27 | 27 |
| 59's SIB1, the same | 27 | 27 |

158's SIB1 read in the first subframe tried each time, and its cell identity is
not 59's. With 59's references alone taken out it was 20 of 27, and mostly after
adding repeats up.

Over 16 recordings at 2640 MHz, 484 blocks, both read in every block. In one
more, `lte_earfcn2950_20261230-164445.bin`, 59 read in 20 of 22, from 10. On other
carriers the same search reads PCI 402 under 190, and 156 under 59 at another
frequency, in most blocks where the plain one read them in almost none.

**Live**, three band 7 scans: the same seven cells in all three, each with its
operator, 158 among them. The two were about level by then, so the recordings
are the evidence for 158 as the weaker one.

A block costs about 75 ms in place of 36, more than the 68 it lasts, which is why
nothing that runs on every block does this.

A fourth scan at 22:20, after the review, listed 59 with PCI 157 beside it and
not 158. Two recordings made just after say 158 could not be received then: it
read in none of 88 blocks, asked for by name with 59 and 157 both taken out,
where 157 read in 87 under 59. 157's SIB1 did not read, in the scan or in a wide
recording. The scan also left 191's unread; in two wide recordings of it the
code before the review and after it both read it in 18 looks of 18.

**What it cannot do.** What the stronger cell sends to its own users stays. In
a pair made with `check-lte-sib1`'s writer, swept once by hand, the weaker read
14 dB down when the other was otherwise idle, and only to about 6 dB down when
it was full. The suite holds 8, 12 and 20 dB with it idle. Only one cell is
taken out for SIB1, and only one of the same bandwidth. No recording of such a
pair at the wide rate is in `testfiles/`, so what holds SIB1 is made up.

The LTE view is the next section. `--lte-chain` still finds cells with the plain
search, though its SIB1 reading is told of the others it found. A strong
cell does leave something behind: PCI 28 on EARFCN 6200, taken out of its own
recording, still read in 1 block of 30.

## The live view (0.88.0, 2026-12-31)

The view named one cell a block, so the weaker of two never showed, and picking
its row in the scan's list only tuned to the frequency. Decided: look about once
a second, list what is there, and show the one picked.

- `lte_session` takes the block's cell out once in every second of signal and
  searches what is left. A cell read for the first time is looked for again in
  the next block. What has been believed is listed under **Cells here**, for 30
  seconds after it last read.
- A picked cell is the only one shown. In the blocks between looks it is found
  where the hold says it has to be, in what is left once the other is out.
- Taking a cell out takes some of the other with it where the two send their
  references on the same elements: 158 lost 8 dB when 59 went, and before that
  its references held the power of both. So RSRP there is what agrees in phase
  with the cell's own sequence, in the whole block
  (`lte_own_reference_power()`). It put 158 2 dB under 59 in
  `lte_b7_two_cells.bin` and 6 dB over it in
  `lte_earfcn2950_20261230-171842.bin`, whichever the search had named.
- RSRQ is against the whole block, so the other cell counts there.
- A finished scan tunes to its first row and picks nothing. A drift re-check
  does not feed the session, which would have forgotten the pick.
- The cells listed are told to the SIB1 reader, so that one can be read from
  under another.

With 158 picked:

| recording | blocks | 158 shown | ordinary block | with a look |
|---|---|---|---|---|
| `lte_b7_two_cells.bin` | 22 | 22 | 45 ms | 68 ms |
| `lte_earfcn2950_20261230-201505.bin` | 44 | 44 | 33 ms | 55 ms |

Live at 2640 MHz the view listed 59 and 157, and kept to 157 in 234 states of
235 once it was picked. 157's SIB1 did not read in 4 s, as in the wide recording
the evening before. 158 was not there to be tried live.

**What it costs.** A block lasts 68 ms and one that takes longer can lose the
next. On the crowded 2660 MHz carrier an ordinary block took 49 ms, as before
this, one with a look about 100, and with the weaker cell picked about 72. A
carrier recorded wide has no places for the hold, so there a picked cell that
the search does not name is shown once a second.
