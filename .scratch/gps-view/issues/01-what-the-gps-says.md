# 01 - Read and keep what the GPS says

Status: resolved

Everything the view needs except the position and the computer's clock.

## What to do

- `core/nmea.h`: HDOP from GGA, UTC date and time from RMC. An empty field is
  normal without a fix and is not an error. Check the sentence's checksum. The
  position stays unread here, and its comment stays true until ticket 04.
- `struct device_clock` and `soapy_clock_status()`: carry them. One more sensor
  read each five seconds; measure what it costs while streaming, as
  device-model ticket 16 did.
- A history of the looks `receiver_clock_poll()` already makes: crystal error,
  correction in force, satellites, HDOP, fix. One reading per look, 24 hours of
  them, the oldest dropped. A reading without a fix says so.
- Take the crystal's error from `update_pulse_drift()`'s reading. A second
  `gps_reference` over the same looks would be a second answer.
- Drop the history when the receiver changes, since the crystal does.

## Checks

- NMEA: a fix, no fix with empty fields, a bad checksum, a cut sentence.
- The history: the wrap at 24 hours, a fix lost and regained, a GPS that stops
  answering (looked at once a minute then, not every five seconds).

## Comments

2027-01-02, 0.96.0. `core/nmea.h`, `runtime/gps_history.h`,
`runtime/gps_runtime.c`; checks in `check-gps-view`.

On the B210, not streaming: the two sentences cost 0.03 to 0.13 ms to read and
the clock 0.07 to 0.3. Streaming, a block took 6.5 and 7.9 ms with the tab open
against 6.5 to 6.6 on Scope, and none was slow.

The receiver is opened once in a run, so there is no change of receiver to drop
the history at.
