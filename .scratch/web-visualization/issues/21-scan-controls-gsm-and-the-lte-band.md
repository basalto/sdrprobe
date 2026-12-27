# 21 - Scan controls: GSM rescan, and choosing the LTE band

Status: resolved, 2026-12-27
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

- [x] `scan gsm` starts a scan and `scan stop` ends it, returning the receiver.
- [x] Back to Scan clears the inspected channel without retuning by surprise.
- [x] The LTE bands offered are the ones this receiver reaches, and none on a capture.
- [x] Changing band mid-scan leaves no result from the old band.

## Comments

**2026-12-27, resolved.** `scan gsm` is the window's Scan button, `scan stop` ends whichever walk is
running and returns the receiver, `gsm back` is Back to Scan, and
`lte band <n>` is the band picker. Each goes through one runtime function the
window calls too (`gsm_scan_begin()`, `gsm_back_to_scan()`,
`lte_choose_band()`). `lte_state` carries `bands`, the list
`view_lte_bands()` gives, so a capture offers none.

Two things came along. Picking a channel or a cell during a scan is now
refused in words; the window ignores that click, and the server had been
retuning under the scan. And changing band also forgets how many cells the old
band's second look dropped, which would otherwise have explained the new
band's empty list.

Run on the B210: scan, stop, rescan to a decoded BSIC, and a band changed
mid-scan.
