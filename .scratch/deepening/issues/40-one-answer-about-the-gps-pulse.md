# 40 - One answer about the GPS pulse

Status: resolved

## What to build

The last pulse was remembered in three places with different rules, and the
crystal judged twice over different windows, by the drift check and by the GPS
tab. Nothing compared the two.

## Comments

Done in 0.99.2, in `receiver_clock.h`: believed, timed, and the crystal over the
last minute. The drift check and the tab both read it, and the tab's own judgement
is gone.

- **Believed and timed are two things.** The first pulse after opening the board
  jumps by a part of a second. The new one begins a second and sets the
  computer's clock; the distance to the old one times nothing.
- **A calibration keeps its own last pulse**, looking four times a second and not
  every five. The rule is the same function.
- The tab still judges a correction of 0 that nobody measured, and the dot still
  does not: that is about the correction and not the pulse.
- `check-gps-view` now runs the real timing, where it had a stand-in.
- Two things look different in the tab. Without a fix the pulse is no longer shown
  as good, since it times nothing. The crystal goes as soon as one look has no new
  pulse, where it stayed for up to 65 s.
