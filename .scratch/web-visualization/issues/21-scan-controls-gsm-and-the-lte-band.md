# 21 - Scan controls: GSM rescan, and choosing the LTE band

Status: ready-for-agent
Raised 2026-12-26, comparing the window's controls with the browser's.

## The gap

- **GSM**: the scan runs only as a side effect of `enter_gsm()`, and only when
  no channel is already chosen. There is no Scan/Rescan and no Back to Scan, so
  after picking a channel a browser cannot scan again. `start_scan()` is
  already in `src/runtime/scan_runtime.c`; the window also sets
  `bandscan.autoselect`, which the command must do too.
- **LTE**: `scan lte` walks whichever band is selected, and nothing in the
  browser can select one. The list must be `lte_bands_reachable()`'s for this
  receiver, never a literal. Choosing a band stops a running scan and clears
  the found list, as `view_lte.c` does.

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [ ] `scan gsm` starts a scan and `scan stop` ends it, returning the receiver.
- [ ] Back to Scan clears the inspected channel without retuning by surprise.
- [ ] The LTE bands offered are the ones this receiver reaches, and none on a capture.
- [ ] Changing band mid-scan leaves no result from the old band.

## Comments
