# Calibrate against the GPS pulse

Status: resolved, 2026-12-28
Raised 2026-12-28.

Between two pulses a perfect clock counts exactly one second of ticks; what
this one counts instead is its error. That measures the crystal with no GSM or
LTE signal on air, and it could be a fourth calibration source.

`getHardwareTime("PPS")` gives the time of the last pulse on the device's own
clock, which runs off the same reference as the tuning. At a 16 MHz master
clock one tick is 0.0625 ppm of a second, so sixty seconds resolves about
0.001 ppm; the pulse's own jitter adds to that and is not known here.

## Measured on the board, 2026-12-28

No correction applied, one after the other, with a poor fix (3 satellites in
use, horizontal dilution 7.6):

| reference | crystal, ppm | |
|---|---|---|
| GPS pulse, 125 s | -3.6385 | sd 0.026 a second; halves 0.0012 apart |
| GSM ARFCN 9 | -3.64 | `centre_ppm` 3.64, 123 measurements |
| LTE EARFCN 6300 | -3.63 | `centre_ppm` 3.63, 116 measurements |
| GPS pulse again, 125 s | -3.6380 | sd 0.025; halves 0.0002 apart |

The signs differ because `centre_ppm` is the residual, the negation of the
crystal's error. The scatter is one tick, so counting is the limit here.

All 125 gaps were one second long in both runs. No pulse was seen in eight
minutes without a fix.

To decide: how long to count, what the gate asks of it, and whether Auto tries
it before GSM.

ADR-0004 applies: residuals from this source never mix with another's.
`ppm` is a whole number throughout the program, so most of the precision is
lost until that changes. An external PPS input would do as well as the GPS.

## Comments

**2026-12-28, resolved.** Measure on GPS on the Calibration tab, and
`--calibrate gps`. Offered only by a receiver with a pulse.

What was to decide: the gate is ADR-0004's, unchanged, plus a clause that the
GPS has a fix, so a lock is 32 pulses and about 35 seconds. Auto does not try
it, because only a GSM calibration enables the drift re-check.

On the board: uncorrected it locked at a residual of 3.62 and suggested -4;
with -4 applied it left -0.37, where GSM ARFCN 9 left -0.36, and still
suggested -4. Measured, staged and applied through the Viewer, it was saved for
the receiver and site. The median reads whole ticks, 0.06 ppm, which a
correction in whole ppm does not notice.

Left: re-checking the drift from the pulse, which needs no retune (ticket 19),
and a correction finer than 1 ppm (ticket 20). Losing the fix part way was not tried on the
board.

**2026-12-28, after review.** Losing the fix and getting it back locked again at
once on the pulses from before, and a pulse that stopped under a standing fix
was never noticed. Either starts the run over now, and `check-gps-calibration`
drives both. A measured number typed again after another no longer reads as
measured.
