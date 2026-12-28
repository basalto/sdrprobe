# A correction finer than one ppm

Status: resolved
Raised 2026-12-28, from ticket 17.

`ppm` is a whole number from the command line to the driver, so a crystal
measured at -3.64 ppm is corrected by -4 and 0.36 ppm is left: 340 Hz at
950 MHz. The whole number is librtlsdr's.

## Comments

**2026-12-28, resolved.** A correction is a double held to a hundredth
(`src/core/ppm.h`). The B210's is made in the tuning asked for, so it takes the
fraction as it is. librtlsdr is given the whole part and the rest is made in
the tuning.

| on the B210 | residual at -4 | at -3.64 |
|---|---|---|
| GSM ARFCN 9 | -0.37 | -0.01 |
| LTE EARFCN 6300 | not measured | 0.00 |
| GPS pulse | -0.38 | -0.02 |

The pulse's median is a whole tick, so it lands within 0.03 ppm.

The suggestion is the centre of the residuals for LTE too; it was the last
block's, which rounding to a whole ppm had hidden.

What reads differently: `suggested_ppm` and `applied_ppm` in the headless
reports, `ppm` in a capture's sidecar and the Viewer's streams can carry
decimals. Whole numbers are written as they were. In the config
`calibration` stays a whole number with `calibration_fine` before it, because
an older build drops a profile whose number it cannot read. That build moves
the fine line to the end when it saves, and there it is ignored: following the
whole one, as first written, it could refine a -4 measured since as -4.3.

**Not tried on an RTL-SDR**: none is attached here. `check-device-profile`
covers the split and not the driver.
