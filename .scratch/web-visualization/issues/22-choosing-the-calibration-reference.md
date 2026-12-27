# 22 - Choosing what to calibrate against, in the browser

Status: resolved, 2026-12-27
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

- [x] A channel can be typed and the measurement starts on that channel.
- [x] GSM and LTE reference scans run from the Calibration tab.
- [x] Clicking a found cell starts a measurement on its EARFCN.
- [x] Changing the reference empties the residual buffer.
- [x] Leaving the tab returns the rate and tuning that were borrowed.

## Comments

**2026-12-27, resolved.** The Calibration tab has an ARFCN field, an EARFCN field, a GSM 900 scan and one
scan button per LTE band this receiver reaches. A click on the scan chart or on
a found cell measures on that channel, and one Stop ends whichever is running.

Commands: `calibrate arfcn <n>`, `calibrate earfcn <n>`, `calibrate scan-gsm`,
`calibrate scan-lte <band>`. No new stream: the tab also subscribes to
`gsm_state` and `lte_state`, which already carry the scan results, the found
cells and the bands.

`src/runtime/calibration_reference.c` holds the choosing, with the LTE scan's
setup out of the overlay, and `check-calibration-reference` covers it. Whatever
was running ends first and the residuals are emptied. Two window faults went
with it: leaving during an LTE scan left the scan marked as running, and Start
did nothing on 4G although the panel says to type an EARFCN and press it.

Run on the B210: a GSM scan, a measurement on ARFCN 113, a band 20 scan that
found cells 28, 59 and 402, a measurement on EARFCN 6200, and the Scope back at
1090 MHz and 2 MS/s after leaving.
