# The B210 reads 5G cell identities on n78

Status: done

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

## Comments

**2026-12-30 - done as `--nr-scan 78`.** The whole band in about 25 s: 49
tunings, 80 ms each, then everything found asked about again.

In the room, four live scans in a row gave the same six cells: 59 at
3564.48 MHz; 402, 191 and 190 at 3620.64; 981 and 703 at 3727.20. The outdoor
recordings read what the script read and two weaker cells it had missed, 981
and 652 at 3727.20, both in every look.

What says these are cells and not the search agreeing with itself:

- The offset it measures follows the receiver's correction. The outdoor
  recordings had -4 ppm applied where -3.64 is right, which is -1.3 kHz at
  3.7 GHz. Over twelve looks the strongest there read -1.1 to -1.7 kHz (126)
  and -0.8 to -2.4 (158); the strongest in the room, corrected, reads -0.3 to
  +0.4 (59).
- Identities repeat and chance does not. In 74 looks on air every identity
  named came back in another look. Noise passes the search in 1 look of 25 and
  named no identity twice.

A cell 4.32 MHz from the tuned centre, the furthest a tuning looks, was seen in
12 looks of 12, as it was in the middle.

The broadcast channel is issue 05. Only n78 is in the table, and no view shows
it.
