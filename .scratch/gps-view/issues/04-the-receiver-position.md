# 04 - The receiver position, for a page that asks

Status: resolved
Blocked by: 03

ADR-0033's amendment is the rule.

## What to do

- Read latitude, longitude and altitude from GGA. `core/nmea.h`'s comment says
  they are deliberately not returned; change it to say where they may go.
- **A stream of its own, `gps_position`**, and no field of any other. A page
  subscribes while it shows the position, so the server needs no switch and a
  page that did not ask is sent nothing.
- **Show position** on the GPS tab, a button that turns to Hide. Off on load, off
  again when the tab is left, and not remembered by the browser.
- Without a fix there is no position: say so, and do not show the last one.
- Nothing in the debug log, in `--calibrate gps`, or in a saved survey.

## Checks

- A page not subscribed is sent no position, beside one that is.
- No other stream's message contains it. Plant an invented position and look for
  its digits in all of them, and in a debug log.
- South and west are negative. Minutes are not decimals of a degree.

## Comments

2027-01-02, 0.96.0. Checked with invented positions: `check-viewer-message` (in
one stream only), `check-viewer-link` (two pages, one asking), `check-gps-view`
(signs, minutes, no fix) and `check-web-layout` (the button). Not seen with a
real one, for want of a fix.

The log is checked by reading and not by a suite: the position is used in
`nmea.h`, `gps_view_model.c` and `viewer_message.c`, and none of them writes to it.
`scripts/viewer_client.py` leaves the stream out unless it is named.

2027-01-02, after review, 0.99.0. An altitude that was not sent is left out, where
it read 0 m. Numbers that are not plain decimals, minutes of 60 and a latitude over
90 are refused: an "inf" would have been sent on as it is, which is not JSON. The
debug log and the report of `--calibrate gps` are now looked through for an invented
position.
