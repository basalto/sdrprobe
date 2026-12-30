# The operator of each cell, live

Status: done

`--nr-scan 78` ends with a pass at 30.72 MS/s over every frequency with a cell
that read, and prints a `sib1` line under each: `read` with the band and
operators, `unread`, `unasked` or `absent`. Built 2026-12-30. About 34 s for the
band, where it was 25 without.

In the room, `home-sala-estar`, four scans in a row:

| Cell | MHz | Operator | Read in |
|---|---|---|---|
| 190, 191, 402 | 3620.64 | 268-03 | 4 of 4 each |
| 981 | 3727.20 | 268-06 | 4 of 4 |
| 703 | 3727.20 | 268-06 | 2 of 4 |
| 983 | 3727.20 | 268-06 | 1 of 4 |
| 85, 982 | 3727.20 | | never, in 3 scans and in 1 |

Cell 85 read as 268-06 in a recording of one second. In the scans that missed
703, its broadcast did not read in most looks, and nothing can be asked of a
look without it.

Nothing was found at 3564.48 MHz in those four, where scans earlier the same day
had cell 59. The version before this one, run in turn with it, did not find it
either. It was back within the hour: three more scans read it in one look each,
as **268-01**. So each of the three carriers here is another operator's.

## Repeats have to be added

The cells at 3727.20 go through versions 0, 2, 3 and 1 of the code, 40 ms each.
Cell 981 is heard every 20 ms, in one direction and then another, and 703 every
40. Those at 3620.64 send version 0 every 160 ms, with more of the code in it.
Blocks read, of those pointed to, over one second there and two seconds of
`captures/nr_n78_3619M_30M72_20261230_sala.bin`:

| Cell | Pointed to | Alone | Added within a look | Added across looks |
|---|---|---|---|---|
| 981 | 66 | 1 | 27 | 62 |
| 703 | 24 | 1 | 6 | 23 |
| 85 | 7 | 0 | 0 | 4 |
| 190 | 42 | 31 | 32 | 41 |
| 402 | 18 | 13 | 13 | 16 |

So `nr_shared_decode()` keeps a sum for each cell, and the scan carries it from
look to look.

## What is left

The browser had no 5G at all: ticket 09.
