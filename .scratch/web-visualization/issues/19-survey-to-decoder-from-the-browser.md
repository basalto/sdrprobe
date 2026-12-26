# 19 - From a survey candidate to its decoder, in the browser

Status: ready-for-agent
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

- [ ] Each of the four actions works from the browser and matches the window.
- [ ] A candidate whose allocation has no decoder offers no decoder button.
- [ ] Opening in the waterfall keeps the chosen tuning after leaving the Survey.
- [ ] Clicking a chart mark selects it; dragging still pans.
- [ ] Window behaviour is unchanged and the moved decisions have checks.

## Comments
