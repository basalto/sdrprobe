# 02 - PCI 330 is seen and hardly ever decodes

Status: resolved 2026-12-29, v0.80.1. See the comments.
Found 2026-12-29, while reading operators for ticket 01.

EARFCN 3475, PCI 330, four ports. The spec records 264 Master Information
Blocks in 292 blocks. On the B210, v0.80.0:

| gain index | blocks | looks at PCI 330 | decoded | RS-SINR, typical |
| --- | --- | --- | --- | --- |
| 30 | 146 | 40 | 0 | 5 dB |
| 38 | 290 | 79 | 4 | 14 dB |
| 38 | 290 | 85 | 5 | -- |
| 45 | 144 | 43 | 6 | 15 dB |
| 60 | 144 | 39 | 2 | 16 dB |

**It is not plain weakness.** EARFCN 3625 decoded 175 of 233 looks at an
RS-SINR of 3 dB minutes earlier, and SIB1, on the same cell, reads in one or
two blocks.

At gain 38 PCI 394 was reported nearly as often (49 and 70 looks) and never
decoded. It has not been shown to be a cell.

## Not known

- Whether the air, the receiver or the program changed. The old figure's build,
  antenna and position were not compared with these.
- Whether the looks that fail share a stage or a port count.

## First steps

- The build that gave 264 of 292, or the nearest that supports the B210,
  alternated with this one on air. That separates the program from the rest.
- A few seconds recorded at 1.92 MS/s, through `make probe-lte-chain`.
- `testfiles/lte_b8_pci330_4port.bin` is the same cell from before.

## Comments

**2026-12-29.** Two things, one on air and one here.

**On air: 330 has lost its margin.** Three seconds recorded at 1.92 MS/s,
fitted in numpy with the sample clock's drift followed. Mean squared
correlation of each primary sequence at the one timing they share, and the
best secondary sequence behind it:

| root | September capture | now | identity now | runner-up |
| --- | --- | --- | --- | --- |
| 0 | 0.70 | 0.28 | 330, 0.535 | 0.278 |
| 1 | 0.03 | 0.11 | 394, 0.272 | 0.153 |
| 2 | 0.12 | 0.24 | 395, 0.294 | 0.216 |

All three have the same frame boundary, so their broadcast channels land on
the same elements. Whether the antenna, its place or the network changed is not
known. September's capture still read 12 of 12 with the old reader, so the
program had not regressed.

**Here: one copy of six or seven was used.** The broadcast repeats every 10 ms
and only the first copy in a block was tried. Over a recording of each carrier,
in the blocks where the search named a cell:

| | first copy | copies added up |
| --- | --- | --- |
| 3475, PCI 330 | 1 of 14 | 14 of 14 |
| 3625, PCI 402 | 15 of 24 | 24 of 24 |
| 1580 tries at wrong identities, four recordings | -- | 0 |

`lte_mib_decode_copies()` adds them up and `lte_broadcast_read()` is the one
reader for the session and the chain walk. Its worst block cost 32 ms.

Live, the two builds alternated, three runs of 12 s each. "Decoded" of "looks":

| | v0.80.0 | v0.80.1 |
| --- | --- | --- |
| 3475, PCI 330 | 0/71, 2/45, 0/65 | 25/37, 36/45, 21/28 |
| 3475, PCI 394 | 0/42, 0/28, 0/40 | 13/34, 16/37, 15/29 |
| 3625, PCI 402 | 57/82, 68/85, 45/87 | 82/85, 83/86, 80/83 |

**394 and 395 are real cells and DIGI's**: each read its own SIB1, MCC 268
MNC 02.

Two faults beside it, also fixed. The session forgot the last message whenever
a block named another cell, so on this carrier it believed nothing; the memory
is kept with the identity it belongs to. And the LTE view showed a message
under whichever cell the latest block named.

`testfiles/lte_b8_three_cells.bin` is the first 16 blocks of the recording.
Captures are not in git, so without it those checks are skips.

**Not done:** the search names 330 in 14 of the 44 blocks. Holding the identity
and timing through the others read 33 of 42, so there is as much again to be
had from not starting over every block.

**2026-12-29, later:** built, as ticket 03.
