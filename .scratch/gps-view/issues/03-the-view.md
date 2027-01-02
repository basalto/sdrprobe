# 03 - The GPS tab

Status: resolved
Blocked by: 01

Read the `web-view` skill first. **Ask how the screen is arranged before building
it**; that was not decided.

## What to do

- `gps_view_model.h`, built from ticket 01's history, sentences included. A
  `gps_state` stream on the clock, not on data. A day is 17 280 readings: send
  the charts reduced, without losing a spike, and only to a page that shows them.
- `receiver_state` says whether the receiver has a GPS, so the page knows
  whether to show the tab.
- The tab is absent otherwise. Digits pick tabs by place, so put it where it
  renumbers none of the others when it comes and goes. A page on the tab when
  the GPS is no longer there goes back to Scope.
- `view gps` stops and retunes nothing, and the decoder behind it goes on. Look
  at how Settings does that and do the same; `enum active_tab` and
  `enum decode_kind` do not change.
- A correction that no longer fits the crystal says so and names the Calibration
  tab.
- The clock chart comes with ticket 02. Leave its place out until then.
- Help entries, `CLAUDE.md`, `AGENTS.md`, and a MINOR version.

## Checks

- The model: no GPS, not answering, no fix, a fix, a fix lost and regained.
- `view gps` during a scan leaves the scan running and the receiver where it was.
- `check-page-contract`, `check-viewer-message`, `check-web-layout`.
- A picture of it. There is no GPS in a capture, so it takes the board or a
  planted model. With the position hidden it is safe to show.

## Comments

2027-01-02, 0.96.0. Arrangement chosen by the operator: readings in a narrow
column on the left, three charts on one time axis on the right.

On the B210, without a fix: the tab is offered and says so. An FM scan went on
under it, 26 retunes with the GPS on screen. What it looks like with a fix has
been seen only with made-up readings (`scripts/gps_planted.mjs`).
