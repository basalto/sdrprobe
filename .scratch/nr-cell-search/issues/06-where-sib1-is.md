# The 5G control channel, to where SIB1 is

Status: done

`src/tech/nr_control.c` is the layout and the message, `nr_sib1.c` the samples,
`nr_polar.c` the code, which the Master Information Block now shares. Built
2026-12-30. Nothing in `sdrprobe` shows it yet: `make probe-nr-sib1` prints it
from a recording at 30.72 MS/s.

`captures/nr_n78_3619M_30M72_20261230_sala.bin`, two seconds, three cells:

| Cell | Direction | Slot, symbol | Read | SIB1's resource blocks |
|---|---|---|---|---|
| 190 | 0 | 10, 0 | 12 of 12 | 30, from 0, 6 or 12 |
| 190 | 1 | 10, 1 | 5 of 13 | the same |
| 190 | 2 | 11, 0 | 7 of 12 | the same |
| 190 | 3 | 11, 1 | 6 of 13 | the same |
| 190 | 4 | 12, 0 | 12 of 12 | the same |
| 191 | 5 | 12, 1 | 13 of 13 | the same |
| 402 | 1 | 10, 1 | 13 of 13 | 42, from 0 |
| 402 | 2 | 11, 0 | 5 of 12 | 42, from 0 |

"Of" is how many times the message was due: every 160 ms, a period nobody told
the reader. The other 2777 looks read nothing.

A cell sends the message once in each direction it transmits in, each with a
time of its own, and all of them are looked at. An earlier version looked only
at the time of the direction whose synchronisation block had been read, and
missed cell 402 twice in 13 when that was another one.

## What says it is right

The tables came from srsRAN and OpenAirInterface, which agree. On air, beyond
the parity, in all 73 messages:

- the 15 spare bits are 0, and the system information indicator says SIB1;
- the blocks named fit, not interleaved, at the same low rate (`mcs 1`);
- all of them came in the first or third frame of 16, the first for the even
  directions and the third for the odd ones. They were free not to.

How alike the reference signals are from one to the next does not decide it:
0.11 to 0.83 where a message read, and up to 0.47 where none did. The highest of
those are mostly in frames where that cell's message was due.

Against noise of its own making, by hand: 198 of 200 at -4 dB, 75 at -7, none
at -11, and nothing in 20000 blocks of noise alone.

**The parity does not quite say whose the message is.** For 48 blocks the
message is 63 bits, and a few of the 65535 other addresses, 6 to 9 of them,
pass as system information's even on a perfect signal. It is the code and the
list decoder together: the address mask is itself one of the code's lightest
words. SIB1's own parity is what will settle it.

## What is left for the operator

The shared channel: LDPC, which nothing here has, then SIB1's message. And the
receiver at 30.72 MS/s in the program rather than in a recording.
