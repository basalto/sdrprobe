# 04 - The WiFi tab

Status: ready-for-agent
Blocked by: 02, 03

Read the `web-view` skill first. The arrangement is in the spec.

## What to do

- `DECODE_WIFI`, its row in `decode_view.c`, a session, a view model and its
  streams. It borrows the receiver at 20 MS/s and gives the rate back.
- Opens on channel 1, 6 or 11, whichever was last used in the run, 6 at first.
  A channel picker for 1 to 13.
- **Networks**: name, channel, security, level, last heard. A hidden one says
  so. **Devices** of the selected network, and those of none: address, frames,
  last heard, names asked for. An address with the locally administered bit set
  is marked random, because it does not last.
- **Frame log**: time, kind, from, to, rate or format, length, level. A sender
  that the frame does not name is blank.
- **Channel use**: the share of time busy, by kind of frame, and the part with
  energy and no frame read, which is also what Bluetooth and ovens look like.
- **Charts**: constellation, channel estimate, and the decode funnel.
- A busy channel sends hundreds of frames a second: batch the log, and bound the
  tables. When a table is full, drop what was heard longest ago and say so.
- **Every string from the air is text, never markup**, and a name may be 32
  bytes of anything, control characters and broken UTF-8 included.
- A receiver that cannot do it is told why, and the tab stays.
- Help entries, `CLAUDE.md`, `AGENTS.md`, a MINOR version. Last of the decode
  tabs moves the digits of Settings and Calibration: check what they are first.

## Checks

- The session with planted frames: the tables full, a hidden name, a network
  that changes channel, one name from several access points.
- A name holding markup, quotes and control bytes, through `viewer_message` and
  in the browser.
- **No name or address in the debug log**: plant one and look for it.
- `check-web-layout`, and a picture over planted networks. A picture over live
  ones is never committed.
