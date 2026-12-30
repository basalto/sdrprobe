# The 5G broadcast channel, to a Master Information Block

Status: done

`src/tech/nr_mib.c`, with the reference signal and the channel in `nr_dsp.c`. Built
2026-12-30 and reported by `--nr-scan` as a `mib` line per cell.

Periods read, over one second of each recording:

| Recording | Cell | Read |
|---|---|---|
| 3564 outside | 158 | 48 of 48 |
| 3564 room | 59 | 48 of 48 |
| 3620 outside | 402, 191 | 48 of 48 each |
| 3620 room | 402, 190 | 48 of 48 each |
| 3620 room | 191 | 40 of 41 |
| 3727 outside | 126, 981 | 48 of 48 each |
| 3727 outside | 652 | 11 of 48 |
| 3727 room | 981 | 48 of 48 |
| 3727 room | 703 | 42 of 48 |
| 3727 room | 983 | 0 of 8 |

Against noise of its own making, in one run by hand, it read 184 of 200 at
-9 dB and all at -7, with no wrong message, and nothing in 4000 blocks of noise
alone. `check-nr-mib` repeats a smaller version: 100 at -9 dB and 300 of noise.
The gate reads cuts of two of these recordings; the table was made by hand.

## What says it is right

The tables came from srsRAN, OpenAirInterface and py3gpp, which agree. On air,
beyond the parity:

- The frame number goes up by exactly 2 every 20 ms through every recording,
  but for one jump in the 3620 MHz one from the room, where samples were lost.
- Cells on one frequency give the same settings and the same frame number.
- The block index agrees with when the block came: 402 at index 1 and 191 at
  index 5 are two slots apart in the standard and 1.0 ms apart in the samples.

## What it says

Every cell here is `sib1 1`, not barred, with 30 kHz for SIB1. So each sends
the message with its operator in it. None is an LTE-only add-on that hides it.

`control 12` is 48 resource blocks in 38.213's table 13-4: 17.28 MHz. That does
not fit 15.36 MS/s, so reading SIB1 takes 30.72, then a control channel (polar
again) and a shared channel (LDPC, which nothing here has).

## Comments

**2026-12-30 - the B210 records at 30.72 MS/s, most times.** Not at first: a
2 s recording had samples missing after 75 of its blocks. UHD keeps 16 USB
buffers, 1 ms at that rate, and the reader is away longer than that while it
hands a block on. A bare reader of UHD lost nothing in 4 s.

How long the reader was away at worst while recording: 6 to 18 ms with the
machine idle, and up to 92 ms with twelve busy loops on its eight cores.

| Buffers | Gaps in each 2 s recording |
|---|---|
| 16 | 75 |
| 128 | 2, 2, 6 |
| 512 | 0, 0, 0, then 0, 2, 0, then 0, 1, 0, 0, 0 |
| 1024 | 0, 0, 0, 0, 0 |

`backend_soapy.c` asks for 1024. A recording can still have a gap on a busy
machine, and its sidecar's `short_blocks` says so.

One made with 512 is kept, `captures/nr_n78_3619M_30M72_20261230_sala.bin`.
Halved to 15.36 MS/s it reads cells 402, 191 and 190 in 100 periods of 100, on
one unbroken frame count.
