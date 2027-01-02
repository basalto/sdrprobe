# 33 - A block belongs to whoever has the receiver

Status: resolved

## What to build

A drift re-check has the receiver on the calibration's channel for a few
seconds. LTE, its SIB1 and the survey each had a guard for that; GSM, FM, TETRA,
SRD and ADS-B had none and decoded those blocks as their own. One gate in
`frame_advance()`.

## Comments

Done in 0.95.4. `check-frame-advance` ran each view in each phase: six were fed,
and the survey was called to turn itself away.

- Worst on GSM, which measures from the channel it is on: another cell's
  messages could go under the name of the one picked. From reading; not seen on
  a receiver.
- The survey and the 5G view have to know the receiver was away, and are told
  when it goes: one times its settle again, the other drops the samples.
- This is ADR-0006's re-check as it was. What it measures has not changed.
- The review found one way to be left unfed: a re-check whose return the tuner
  refused, with the check then turned off, never asked again. It does now.
