# The page says what the receiver's clock and GPS are doing

Status: resolved, 2026-12-28
Raised 2026-12-28. The B210 clone has GPS, PPS and possibly 10 MHz connectors;
the operator connected a GPS antenna and nothing in the program could say it
had no fix.

Show, for a receiver that can tell: the clock source, whether an external one
is locked, whether the GPS has a fix, and whether its pulse arrives. Nothing
for one that cannot. **No position**: a page can be served to other machines.

## Measured on the board, 2026-12-28, UHD 4.11

- Sensors `gps_gpgga`, `gps_gprmc`, `gps_time`, `gps_locked`, `gps_servo`,
  `ref_locked`; clock and time sources `internal`, `external`, `gpsdo`.
- The GPS answers, with no fix in eight minutes, no pulse, and no satellite in
  use. GGA counts satellites *in use*, so that does not say none are heard.
- `ref_locked` is false on `external` and on `gpsdo`: no 10 MHz arrives.
- **On the internal time source the last pulse moves every second with no GPS
  pulse at all**, because the device makes its own. `gpsdo` has to be selected
  before the reading means anything.
- Reads cost under 0.3 ms each while streaming at 2 MS/s, over 45 s with no
  overflow -- except `gps_time`, 0.43 to 0.56 s, which is not used.

## Comments

**2026-12-28, resolved.** `clock` in `receiver_state`, on the line under the
tabs. `src/runtime/receiver_clock.h` asks every five seconds, and once a minute
when the GPS has stopped answering. An RTL-SDR and a capture say nothing.

About an hour after the measurements above the GPS had a fix, with three
satellites in use, and the page said so: `own crystal, GPS fix (3 satellites in
use), pulse arriving`. A 35 s run read 534 blocks with none slow.

**2027-01-02.** "No position" is narrowed, not dropped. `receiver_state` still
carries none. The GPS view may show it to a page that asks, as a stream of its
own: `.scratch/gps-view/`, and ADR-0033's amendment.
