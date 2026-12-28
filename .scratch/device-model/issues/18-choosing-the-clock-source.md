# Choose the clock source

Status: needs-info
Raised 2026-12-28.
Blocked by: a 10 MHz reference to connect. Neither `external` nor `gpsdo`
locks today (ticket 16).

A setting for `internal` or `external`, offered only where the device lists
it. The hard part is not the control: a correction measured on the crystal is
wrong the moment another reference takes over, so the calibration profile
(ADR-0018) would have to name the clock it was measured on, and
`device_profile.ppm_drifts` stops being a constant.
