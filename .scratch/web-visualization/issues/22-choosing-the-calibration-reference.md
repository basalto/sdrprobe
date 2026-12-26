# 22 - Choosing what to calibrate against, in the browser

Status: ready-for-agent
Blocked by: 21
Raised 2026-12-26, comparing the window's controls with the browser's.

## The gap

`calibrate gsm|lte` starts against whatever channel happens to be staged. The
window lets an operator type an ARFCN or EARFCN, scan GSM for a reference,
scan an LTE band, and click a found cell to start on it.

The LTE scan's setup (borrow, retune to 1.92 MS/s, `lte_scan_begin()`,
`cal.lte_scanning`) is inline in `gui/overlay_calibration.c` and has to move to
the runtime first. Changing any input resets the residual buffer; keep that,
because residuals from two references must never share one (ADR-0004).

Applying stays two steps (ticket 18). **Declined:** claiming a legacy
correction from the browser; that stays in the window and
`--claim-calibration`.

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [ ] A channel can be typed and the measurement starts on that channel.
- [ ] GSM and LTE reference scans run from the Calibration tab.
- [ ] Clicking a found cell starts a measurement on its EARFCN.
- [ ] Changing the reference empties the residual buffer.
- [ ] Leaving the tab returns the rate and tuning that were borrowed.

## Comments
