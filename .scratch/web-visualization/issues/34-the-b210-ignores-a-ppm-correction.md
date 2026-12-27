# 34 - The B210 ignores a PPM correction

Status: resolved, 2026-12-26
Raised 2026-12-26, measured on air while verifying ticket 18. Not a web fault:
it is the SoapySDR backend's, and it affects the window alike.

`soapy_set_ppm()` (`src/runtime/backend_soapy.c`) passes the correction on
only when the driver has frequency correction, and otherwise remembers it and
returns success. `device_profile.h` still says `has_ppm_correction = 1` for
this receiver. The program therefore shows a correction as applied, saves it,
and tunes exactly as before.

Measured against GSM ARFCN 113: 0 ppm applied, -4 suggested. With -4 applied
the suggestion became -9, where a correction that took effect would have left
it near -4. Each further Apply would walk it further out.

The likely fix is to apply the correction in the backend, by scaling the
frequency asked for. It should be verified the same way, by calibrating again
after applying. A correction saved on this receiver before the fix is still a
sound measurement if it came from a first calibration at 0 ppm.

## Comments

**2026-12-26, fixed.** The driver reports no frequency correction, so
`backend_soapy.c` makes it in the frequency it asks for and reports the one
that was wanted. A driver that has its own control still uses it. The sample
clock is left alone. `check-device-profile` pins the direction.

Verified on air against ARFCN 113, each a stable lock:

| applied | suggested |
|---|---|
| 0 | -5 |
| -5 | -5 |
| +20 | -5 |

A correction saved on this receiver after more than one Apply on an older
build has walked past the right value and needs measuring again.
