# 19 - From a survey candidate to its decoder, in the browser

Status: resolved
Raised 2026-12-26, comparing the window's controls with the browser's.

## The gap

The browser can select a candidate and go no further. The window can:

- **open it in its decoder**, chosen from the band plan (GSM, ADS-B, LTE, FM);
- **open it in the waterfall**, tuned `SURVEY_OFFSET_HZ` off centre, giving up
  the survey's receiver lease so leaving does not restore the old tuning;
- **sweep around it**, `SURVEY_SCAN_HALF_SPAN_HZ` either side;
- **go back** to the sweep that narrowing replaced.

All four live in `handle_survey_input()` (`src/gui/view_survey.c`), with
`survey_keep_current()` and `survey_sweep_span()` static beside them. The
server cannot link that file, so the decisions move to `src/runtime/`, and the
window calls the moved versions. Preserve what the window's comments record:
LTE snaps to the channel raster, and FM is tuned without starting a band scan.

**Also a bug:** the panel says "click a candidate in the chart or the list",
and only the list has a handler (`web/views/survey.js`). The chart needs a
click that is told apart from the drag that pans it.

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [x] Each of the four actions works from the browser and matches the window.
- [x] A candidate whose allocation has no decoder offers no decoder button.
- [x] Opening in the waterfall keeps the chosen tuning after leaving the Survey.
- [x] Clicking a chart mark selects it; dragging still pans.
- [x] Window behaviour is unchanged but for what the comments list, and the moved decisions have checks.

## Comments

**2026-12-26, resolved.** The four actions are `src/runtime/survey_handoff.c`,
called by the window's buttons and by `survey around`, `survey back`,
`survey waterfall` and `survey inspect`. `survey_state` carries
`can_go_back` and the decoder button's own text, empty when there is no
decoder. The page's range fields follow what was swept, as the window's do.

Run over the B210 in a real browser: a sweep of band II, around one station and
back; the waterfall on it, whose tuning was still there on returning to the
Survey; then FM, LTE and GSM, each ending on the candidate's own channel.
ADS-B was not tried on air.

**Two faults moved with the code, and both are fixed. The window changes with
them:**

- LTE was never tuned. `lte_earfcn_downlink_hz()` returns 1 on success and the
  branch tested for 0; entering the view then parked the receiver in whichever
  band its picker last had. The carrier's band is picked now, and the channel
  tuned.
- GSM was tuned and then walked away from. Entering the view with no channel
  chosen starts a band scan, which picks its own. Seen on air: a candidate at
  936.8723 MHz ended on 940.7. The channel is chosen before the view is
  entered now.

- While a drift re-check has the receiver, opening the waterfall or a decoder
  is refused. It used to go ahead and lose the chosen tuning when the check
  ended.

The browser could also select or sweep during "Ask again", which stranded what
the pass had borrowed. The server refuses both now, as the window does.

One more difference in the window. When the waterfall's texture cannot be allocated the
window used to stay on the Survey; it now ends on the Scope with the old one.
