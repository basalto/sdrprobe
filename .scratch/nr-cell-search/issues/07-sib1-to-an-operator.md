# 5G's SIB1, to the operator

Status: done

`src/tech/nr_shared.c` and `nr_ldpc.c` for the channel, `nr_sib1_read()` for the
samples, `nr_sib1_message.c` for the message. Built 2026-12-30. `make
probe-nr-sib1` prints it from a recording at 30.72 MS/s; `sdrprobe` does not use
it yet.

`captures/nr_n78_3619M_30M72_20261230_sala.bin`: 57 of the 73 blocks pointed to
read, in all three cells, and all 57 say **MCC 268 MNC 03, band 78**.

| Cell | Direction | Pointed to | Read |
|---|---|---|---|
| 190 | 0 | 12 | 12 |
| 190 | 1 | 5 | 2 |
| 190 | 2 | 7 | 4 |
| 190 | 3 | 6 | 6 |
| 190 | 4 | 12 | 7 |
| 191 | 5 | 13 | 13 |
| 402 | 1 | 13 | 13 |
| 402 | 2 | 5 | 0 |

## What says it is right

The code's table came from srsRAN and Sionna, which agree on every entry. On
air, beyond the 16 bits of parity:

- every block of one cell is the same to the bit, whichever direction and
  resource blocks it came in, and different from the other two cells';
- each cell has an identity of its own, and 190 and 191 share a tracking area;
- the band is after the operator and the schedule of other messages, and reads
  78, where it was heard.

Against noise of its own making, by hand, for the size cell 190 sends: 200 of
200 at -4 dB, 59 at -5, none at -6, and nothing in 2000 blocks of noise alone.

Two things this recording cannot show were wrong at first and are held by
planted signals: a loud one, whose soft bits ran past what stood for a known
zero (9 of 73 read at 64 times this level, 57 now), and a transmission that
begins on an odd block, whose pairs of blocks were counted from the wrong place.

The 16 not read are weak: their soft bits agree with the message known from the
others less than those of nearly every block that read. Adding repeats together
would be the way to have them.

## What it does not cover

More than two bits to a symbol, scattered resource blocks, and the rows of
38.214's table 5.1.2.1.1-2 with mapping type B (6 to 11, 15 and 16), where the
reference signal goes by where the transmission begins and not by the slot.
None is on air here. Where a transmission ends after the tenth or
eleventh symbol, srsRAN has two reference symbols where this has three; no cell
here sends one, so nothing has settled it.

## What is left

The program itself. `--nr-scan` runs at 15.36 MS/s, where the control channel
does not fit, so it would have to look again at 30.72 about each cell it read.
