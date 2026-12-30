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

- **The weaker of two on one peak is still missed in about four blocks of ten**
  where its broadcast could be read, so a scan can leave it out, and its SIB1
  often does not read beside the stronger one's.
- Three cells on one primary sequence, or two at different instants.
- The search still names a false identity now and then, 51 and 55 at 2640 MHz
  mostly. None ever reads, so no scan lists one.
