# 02 - The computer's clock against GPS

Status: resolved
Blocked by: 01

How far this computer's clock is from GPS time. **How good it can be is not
known yet; measure before writing the view's sentence.**

The device stamps each pulse on its own clock. Reading that clock between two
readings of the computer's says when the pulse was in the computer's time, and
the sentence says which second it was. That should be good to about a
millisecond, the cost of the read over USB. It is an expectation, not a
measurement.

## What to do

- On the B210, for a few minutes: the scatter of the offset, how long the read
  takes while streaming, and the offset NTP reports at the same time.
- **Which second a pulse was is the trap.** A sentence is sent after the pulse it
  names, and the driver hands back the last one it has, which may be a second
  old. Wrong, it is off by exactly one second and looks steady. Settle it against
  NTP, and refuse the reading when sentence and pulse cannot be paired.
- Use the wall clock here and only here. Everything else is on
  `monotonic_seconds()`.
- If milliseconds do not hold up, show whole seconds and say so.
- Add it to ticket 01's history.

## Checks

The pairing and the subtraction as a function of plain numbers: a sentence one
second old, a pulse that arrives between the two reads, no fix, midnight.

## Comments

2027-01-02, 0.96.0. Built and checked with plain numbers (`runtime/gps_clock.h`).
**Not measured with a fix**: the board's GPS is indoors and had none in about 50
minutes. Still to do, where it can see the sky:

- the scatter of the offset, and the offset against NTP's at the same time;
- the sentence's age at the pulse, which the 10 to 900 ms bounds are about;
- then "good to about a millisecond" in `web/help.js`, which is an expectation.

Measured without a fix: the moment of the last pulse, put on the computer's
clock, repeated to about 50 us. Sentences come twice a second and were 0.03 to
0.53 s old when read. NTP said +0.57 ms with 2.7 ms of jitter. There is no
new pulse without a fix.

2027-01-02, after review. An age over a second cannot be told from a clock that is
a second ahead, and `gps_clock.h` and a check say so. What the age comes to with a
fix is still to be measured.

2027-01-02, 0.99.1. **Measured with a fix**, outdoors, 4 satellites, HDOP 1.4 to 8.7.

- While streaming, 85 looks over 7 minutes: median +0.03 ms, from -0.11 to +0.16.
- Without streaming, 239 looks over 4 minutes: +0.08 to +0.43 ms, none refused. NTP's
  last offset was +0.52 ms with 2 ms of jitter.
- A sentence was 0.05 to 0.56 s old when read, so never near the second that
  cannot be told. The 10 to 900 ms bounds stay.
- **The first look after opening was wrong**, by 7 to 212 ms in four of five
  openings and refused in the fifth: the board's last pulse is then from before it listened to the
  GPS. The reading now waits for a pulse that has moved, and a check holds it.
