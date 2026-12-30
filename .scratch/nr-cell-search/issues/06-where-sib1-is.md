# The 5G control channel, to where SIB1 is

Status: done

`src/tech/nr_control.c` is the layout and the message, `nr_sib1.c` the samples,
`nr_polar.c` the code, which the Master Information Block now shares. Built
2026-12-30. Nothing in `sdrprobe` shows it yet: `make probe-nr-sib1` prints it
from a recording at 30.72 MS/s.

`captures/nr_n78_3619M_30M72_20261230_sala.bin`, two seconds, three cells:

| Cell | Slot | Read | SIB1's resource blocks |
|---|---|---|---|
| 191 | 12 | 13 of 13 | 30, from 0, 6 or 12 |
| 190 | 10 | 12 of 12 | 30, from 0, 6 or 12 |
| 402 | 10 | 11 of 13 | 42, from 0 |

"Of" is how many times the message was due: every 160 ms, a period nobody told
the reader. The other looks, 532 of 575 at places where it could have been but
is not sent, read nothing.

Cell 190 also read seven times in slot 11, weaker and with other blocks named.
That is where the message for its next two directions goes, so it is probably
the same cell heard off a beam pointed elsewhere.

## What says it is right

The tables came from srsRAN and OpenAirInterface, which agree. On air, beyond
the parity, in all 43 messages:

- the 15 spare bits are 0, and the system information indicator says SIB1;
- the blocks named fit, not interleaved, at the same low rate (`mcs 1`);
- each cell keeps to one slot in 16 frames, which it was free not to;
- the reference signals look alike from one to the next where a message was
  read, and hardly at all elsewhere: at most 0.30 where nothing read.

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
