# One candidate per step on the B210

Status: done

A sweep of 3400-3800 MHz on the B210 listed 247 candidates and 244 of them sat
on a step centre, one every 1.6 MHz. None was `step-centre`, because that flag
is only tested when the DC filter is off.

## What it was

Not a DC offset. The mean of a block was already under half a count: the
AD9361 tracks it. What is left is the low-frequency noise of a
direct-conversion tuner, around its own oscillator and tens of kilohertz wide.
One second recorded at each of six tunings, centre bin over the median, before
and after:

| MHz | before, dB | after, dB |
|---|---|---|
| 100.8 | 7.2 to 8.0 | 1.5 and under |
| 435.2 | 9.7 to 11.3 | under 1 |
| 1500.8 | 13.5 to 16.2 | under 1 |
| 2450.8 | 11.4 to 12.4 | under 1 |
| 3557.6 | 7.0 to 17.7 | 1.2 and under |
| 3624.8 | 16.5 to 23.2 | under 1 |

Subtracting a mean, or a line per transform window, leaves the shoulders.
Cutting them out would leave a blind strip in every step.

## What was done

`soapy_set_frequency()` parks the oscillator one sample rate away and the
device shifts back digitally (`OFFSET`, `device_oscillator_offset()`). It is
in the backend because it is a fact about that receiver, so every view gets
it. It is made again after a change of rate.

**It does nothing where there is no room**, which includes the whole LTE cell
at 15.36 MS/s: there the noise stays at the centre, as before.

## Checked on air, old build against new, alternated twice

- The same sweep: 247 candidates to 13, none on a step centre.
- EARFCN 6300 for 10 s: 144 and 144 broadcasts read against 143 and 144; mean
  SINR 24.8 and 25.0 dB against 25.8 and 26.2; mean offset 2.92 and 2.95 kHz
  against 2.94 and 2.95. SIB1 read every time.
- 88-108 MHz: the strongest stations are the same ones.
