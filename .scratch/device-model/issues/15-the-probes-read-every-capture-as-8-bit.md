# The probe tools read every capture as 8-bit

Status: needs-triage
Raised 2026-12-26, from the review of web-visualization ticket 38. Found by
reading, not reproduced.

`probe-signal`, `probe-ook` and `probe-srd` (`scripts/signal_report.c`,
`ook_report.c`, `srd_report.c`) convert with a built-in RTL-SDR profile and
never open the capture's sidecar. Given a 16-bit capture, such as one saved
from the B210, they should misread it and print a confident report.
`capture_sidecar_read()` already answers the question they skip. The other
tools in `scripts/` that take a capture want the same look.

A change to a diagnostic's loader has no check behind it: diff the whole
report over an 8-bit capture before and after, and expect it unchanged.

## Comments
