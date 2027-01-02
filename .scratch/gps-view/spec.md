# A GPS view

A tab for a receiver that has a GPS: whether it has a fix, what it says, and
what its pulse says about the receiver's crystal and the computer's clock.
Decided with the operator 2027-01-02.

## Decided

- **Offered when the receiver has a GPS**, with or without a fix, and when the
  GPS has stopped answering. Waiting for a fix is when it is most wanted. Not
  offered for an RTL-SDR or a capture.
- **Opening it moves and stops nothing.** What was running goes on behind it, as
  behind Settings.
- **It only shows.** Measuring and applying a correction stay on the Calibration
  tab, and the view points there.
- **It says**: fix, satellites in use, HDOP, UTC date and time, whether the
  pulse arrives, and how far the correction in force is from the crystal.
- **Three charts over time**: the crystal's error with the correction in force
  as a line; satellites in use and HDOP, with a fix lost and regained marked;
  the computer's clock against GPS. No fix is a gap, never a line across one.
- **History is this run's, up to 24 hours**, one reading every five seconds from
  the start of the program whether or not the tab is open. No file.
- **The receiver position is hidden until a page asks**, and only that page is
  sent it (ADR-0033's amendment).
- The GPS line under the tabs stays as it is.

## What the driver gives

UHD 4.11 has `gps_gpgga`, `gps_gprmc`, `gps_time`, `gps_locked` and `gps_servo`.

- GGA: UTC time, position, altitude, quality, satellites in use, HDOP.
- RMC: UTC date and time, speed, course.
- **Nothing for one satellite**, so no sky plot and no signal bars.
- `gps_time` takes about half a second and is not used.

## Not in it

Speed and course, a scatter of the position, a map, and history kept between
runs.

## Tickets

1. `01-what-the-gps-says.md` -- read and keep it
2. `02-the-computers-clock-against-gps.md` -- measured on the board first
3. `03-the-view.md` -- the tab and its charts
4. `04-the-receiver-position.md` -- shown to a page that asks
