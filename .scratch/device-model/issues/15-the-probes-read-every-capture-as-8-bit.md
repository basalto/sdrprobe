# The probe tools read every capture as 8-bit

Status: resolved, 2026-12-28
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

**2026-12-28, resolved.** Reproduced first: `make probe-signal`, defaults, on
`gsm_arfcn_69` read a carrier 22.7 dB up from the 8-bit file and "no carrier",
-25.7 dB, from the 16-bit copy, over 4.06 s of a 2.03 s capture.

Every tool in `scripts/` that takes a capture had the fault, not only the three
named: `probe-fcch`, `probe-fm-filter`, `probe-periodicity`, `probe-nbiot`,
the GSM, ADS-B and LTE chain walks, and `bench-dsp`. All of them open a
capture through `scripts/probe_capture.h` now, which asks
`capture_sidecar_read()`, and convert through `sdr_dsp_convert_iq()`. `rescale-capture` takes 8-bit by design and
refuses anything else.

- Whole probe reports over `testfiles/`, before and after: unchanged.
  `bench-dsp` prints timings, so it has no such comparison.
- The same reports over `build/testfiles16/`: the same, except the lines that
  name the container and the few levels printed in the device's own counts.

**The three chain walks did not compile**, since `src/` grew folders
(`#include "gsm_dsp.c"`). Fixed, and `check-probe-sources` compiles every C
file in `scripts/` in the gate. `check-probe-capture` covers the loader.
`check-touched` now asks `make` for each rule's prerequisites instead of
reading them out of the Makefile: it could not pick either new check
otherwise, and had been missing `check-layers` and every `web/` file the same
way. `check-touched-picks` holds that.

A capture with no sidecar is still read as 8-bit, as the program does, so a
16-bit file separated from its `.json` still misreads. The sample rate is still
the `RATE_` argument; no tool takes it from the sidecar.
