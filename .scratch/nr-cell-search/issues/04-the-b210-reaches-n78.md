# The B210 reads 5G cell identities on n78

Status: needs-triage

This effort was closed because an RTL-SDR cannot capture a 30 kHz
synchronisation block. A B210 can. On 2026-12-29 a throwaway script correlated
one second at 15.36 MS/s, at 26 tunings over 3400-3800 MHz, against NR's
primary and secondary sequences on the 1.44 MHz raster:

| Block at, MHz | PCI | Secondary, best and next | Named in |
|---|---|---|---|
| 3564.48 | 158 | 0.91, 0.21 | 40 of 40 |
| 3620.64 | 402 | 0.67, 0.15 | 40 of 40 |
| 3620.64 | 191 | 0.60, 0.24 | 40 of 40 |
| 3727.20 | 126 | 0.96, 0.24 | 40 of 40 |

Everything else read about 0.13 against 0.13, the empty slice at 3406 MHz
included, and a planted cell came back as itself. The three carriers are in
`captures/nr_n78_*` on the machine that took them.

**A survey does not find these.** The same band swept with
`--survey-confirm` confirmed only a 40 MHz harmonic of the receiver's own
clock: a synchronisation block is up for a few milliseconds in twenty.

Not read: the broadcast channel, so no operator is known.
