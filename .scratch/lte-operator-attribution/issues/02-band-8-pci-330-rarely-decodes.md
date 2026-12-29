# 02 - PCI 330 is seen and hardly ever decodes

Status: needs-triage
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
