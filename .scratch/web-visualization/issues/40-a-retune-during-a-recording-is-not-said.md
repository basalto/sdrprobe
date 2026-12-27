# 40 - A retune during a recording is not said

Status: resolved, 2026-12-27
Raised 2026-12-27, reviewing the web parity branch.

Nothing stops or marks a recording when the receiver is retuned under it. The
sidecar keeps the frequency and the sample rate the recording started with, and
the page says "saved". Opening the LTE view during a 30 s SRD recording changes
the rate too, so the rest of the file is read at the wrong one.

The recorder has always done this and the window shares it. A browser makes it
easier to reach, because a second page can retune.

Two directions: refuse a retune while recording, or end the recording there and
say so.

## Comments

2026-12-27. Took the second direction: the recording ends and says so. Refusing
would let one page hold the receiver for 30 seconds against everyone else.

- `receiver_lifecycle.samples_break` is called by every retune, rate change and
  Settings apply before the device is written to, on the live path too, so
  the file ends where its sidecar's tuning does. Its start is ticket 41. The sidecar's
  duration is what was kept.
- The page says "stopped early: the receiver was retuned" in the line under the
  tabs. The window had nowhere to say how a recording ended; it now has a line
  at the bottom left, on every screen, until the next recording.
- A retune the receiver refuses ends the recording as well: the samples were
  interrupted by the attempt.
- The drift check retunes every five minutes with nobody asking, so it waits
  for a recording to finish. A recording asked for during the five seconds the
  check takes is refused with that reason.

Checked on the B210: a 30 s SRD recording, and the LTE view opened from a second
client. The file ended at 6.291 s, 96 whole blocks, sidecar at 434 MHz and
2 MS/s. The window's line was looked at with stand-in text on the LTE, ADS-B
and spectrum screens; no real recording was cut short in the window. The drift
check's wait has no check of its own.
