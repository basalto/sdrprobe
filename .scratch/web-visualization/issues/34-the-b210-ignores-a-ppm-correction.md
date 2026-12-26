# 34 - The B210 ignores a PPM correction

Status: needs-triage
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
