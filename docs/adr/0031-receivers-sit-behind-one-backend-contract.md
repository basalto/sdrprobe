# Receivers sit behind one backend contract, reached through SoapySDR

## Status

accepted; recorded 2027-01-02. The contract dates from 2026-09-08 and the
SoapySDR backend from 2026-10-25.

## Context and decision

The program was written against librtlsdr, and its calls were spread through
it. A USRP B210 then had to be driven as well, and it differs in sample
container, reach, rates, gain and clock.

**Every receiver is driven through one contract**, `struct device_backend` in
`src/runtime/device_backend.h`, and no driver header is included outside the
backend that needs it. What a receiver *is* stays apart from how it is driven:
the facts are data, in `src/core/device_profile.h`. A capture is a backend too,
and mostly refuses, because a recording holds one tuning at one rate.

**The B210 is reached through SoapySDR's C API**, not through UHD directly.

**ADR-0003 does not forbid this.** It keeps signal processing free of outside
libraries so that the DSP checks link `-lm` only. A driver library moves
samples and settings and computes nothing, and the DSP never sees it.

## Considered options

- **UHD directly** -- fewer layers between the program and the board, but the
  backend would serve one family of devices. `backend_uhd.c` stays as a stub
  that refuses, and nothing depends on it.
- **SoapySDR for the RTL-SDR as well** -- one backend fewer, but it would make
  SoapySDR a requirement for everybody and replace a path that works.
- **Driver calls behind `#ifdef` where they are used** -- no contract to
  design, and no way to check a refused retune without hardware.

## Consequences

- SoapySDR is optional. A build without it refuses such a device in words, and
  `make check` needs no driver beyond librtlsdr.
- A fake backend reaches the failure paths, so a refused retune is checked
  without a receiver (ADR-0012).
- SoapySDR hides differences that matter here, so the backend has to make them
  good: where its driver does not apply a frequency correction, the backend
  corrects the tuning itself.
- The handoff is still ADR-0002's single slot. Lost samples are reported
  through the contract and are not a reason to queue.
