# 39 - The serving loop loses about one block a minute on FM

Status: needs-triage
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
