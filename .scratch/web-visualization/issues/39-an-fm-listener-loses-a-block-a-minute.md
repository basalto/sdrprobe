# 39 - The serving loop loses about one block a minute on FM

Status: resolved, 2026-12-28
Raised 2026-12-27, measuring ticket 30.

`sdrprobe web` on the FM view loses about one sample block a minute, live and
over a capture: 10 in ten minutes on the B210. Each is a 65 ms skip in the
sound and a gap in the RDS bits.

The loop is busy 40 to 50 ms of each 65.5 ms block on this machine, so any
pause over about 20 ms costs a block. The slow blocks come in groups of a few,
some over 100 ms. What causes the pauses was not found. Polling the link more
often does not help (17 lost against 17 in 420 s).

`gprof` counted about 17 ms a block in this program's own functions, most of it
in the RDS front end, the sound and the spectrum. It does not see time spent in
the maths library, so the rest is probably there. Not confirmed.

Two directions, neither tried: make the FM decode cheaper, or let the
acquisition slot hold more than one block, which contradicts ADR-0002.

## Comments

**2026-12-28, 0.71.4.** The pauses are the processor slowing down, not the
program. Counted with the hardware counters over a capture, a typical block and
a slow one run the same 180 million or so instructions:

| block | clock | instructions a cycle | FM decode |
|---|---|---|---|
| typical | 2.6 GHz | 2.17 | 32 ms |
| slow | 1.85 GHz | 1.4 | 71 ms |

The processor was at 92 C and its throttle counters run to a million. The fall
in instructions a cycle is probably its other thread or the memory being busy;
that was not separated. The memory of RDS bits growing is not a cause: a block
costs the same with none and with 32768.

So the decode was made cheaper, and ADR-0002 stands. The guess about the maths
library was right. The pilot loop runs for every sample, once for the sound and
once for RDS, and asked for an arctangent whose answer was already known and for
sines and cosines of two and three times an angle it had just taken them of. Old
and new in one process, over `fm_rds_tsf.bin`: the two stages went from 24.7 ms
a block to 13.3, with every sound and baseband sample the same.

Live on the B210 at 89.5 MHz with one listener, five minutes each, alternated:

| build | mean pass | passes over 65.5 ms | blocks lost |
|---|---|---|---|
| old | 39.3 ms | 18 | 2 |
| new | 24.3 ms | 3 | 0 |
| old | 39.6 ms | 19 | 3 |
| new | 24.2 ms | 2 | 0 |

Over the capture, the two builds side by side for 420 s, which is 6562 blocks:
the old one took 6546 of them and the new one 6562.

A block can still be lost if the processor slows for longer than was seen here.
If that happens, the sound and RDS can share one pilot loop: they run the same
one over the same samples. Not built, and not measured. Working out the lock's
coherence only when it is read was tried and saves nothing.

`check-fm-dsp` holds the phase error to the arctangent. No check can hold the
cost, which depends on the machine: `make bench-dsp` lists the FM stages now,
and `--debug-log` says when a pass is slow.
