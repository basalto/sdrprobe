# 23 - An FM scan that can be stopped

Status: resolved

## What to build

Put the FM band scan's three passes behind a session that says where it wants
the receiver and is told whether it moved, and stop it when its view is left or a
calibration opens over it.

Ticket 01 had found that there was no `leave_fm()` and left it. On the B210 on
2027-01-01, with 0.94.2, opening the FM tab began a scan by itself and a
calibration on ARFCN 9 started over it took 3 readings in 15 s, at +14, -5 and
-6 ppm, where the same one alone took 204 at 0.00. On another tab the scan stood
still and kept its claim busy, so the drift re-check never ran.

## Comments

Done in 0.94.3: `src/tech/fm_scan_session.{c,h}`.

- The same calibration over a scan takes 203 readings, the last at 0.06 ppm.
- The old and new code were run over 3000 made-up bands: 109 100 lines of tunings,
  final lists and last sentences, the same but for an empty band's, which said
  "Stopped; 0 carriers found." and says "No carriers found."
- On the air, two scans each in turn with 0.94.2's: 25 or 26 carriers, the same
  seven stations named, 34 to 37 s.
- A refused tuning ends the scan and says so. It was ignored, and on a visit the
  carrier was then credited with what the station before it said.
- A scan that finished never gave up its claim. It keeps the tuning it chose now,
  so the claim is committed.
- `scan fm` is refused when the FM view is not up, as `scan gsm` and `scan nr`
  are. From the Scope it tuned to 88.3 MHz and stayed there. `scan lte` still
  goes straight to its scan.
- Coming back to the view after one was cut short begins another. One ended by
  Stop stays ended.
- `scan fm` during a scan does nothing. It used to begin again.
