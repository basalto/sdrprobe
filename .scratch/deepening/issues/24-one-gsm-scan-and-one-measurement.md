# 24 - One GSM scan and one calibration measurement

Status: resolved

## What to build

Measuring a named channel was written twice, and so was the GSM walk. The copies
the page used were the ones no check ran. Have the page's Start drive
`startup_session`, which could already measure a named channel, and have every
GSM scan take its walk from one session.

What the page shows has to survive: tone hits and misses, spread, a centroid
reading between tones, and measuring that goes on past the lock. Which channel a
scan of the GSM tab ends on stays in its adapter. GPS stays separate.

## Comments

Done in 0.94.4: `src/tech/gsm_scan_session.{c,h}`, `keep_measuring` in
`startup_session`, and `tests/page_calibration_test.c`, which was written against
the old code first. There it failed two of its checks, both below.

- A step the receiver refused ended the page's scan at that step, and its line
  still said "Scanning GSM 900". It goes on, and says how many were refused and
  why, as the GSM tab does.
- On the B210, old against new: ARFCN 9 and EARFCN 6300 read the same centres to
  0.01 ppm, a GSM scan took 13.6 s and chose ARFCN 17 both times, and
  `--calibrate` prints the same lines.
- The page waited two seconds before it believed a block, at Start and after an
  Apply. `--calibrate` never did, and a retune throws the old blocks away. From
  5.5 ppm to -3.64, the first reading after the change was 0.00. Not tried with
  an RTL-SDR.
- The reviews found two things lost on the way, both put back: the tone's
  confidence beside a centroid, which was showing decibels, and the last scan's
  chart when another is refused for its rate.
- `scan_plan.h` is in `tech/` now, so a model may include it and its bound is no
  longer written twice.
