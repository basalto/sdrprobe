# 27 - GSM decode options and the ADS-B hold

Status: ready-for-agent
Raised 2026-12-26, comparing the window's controls with the browser's.

## The gap

- **GSM**: Filter, FnCFO and Trellis change the decode itself, through
  `gsm_session_toggle_option()`. Amp and Derot change only how the symbols are
  drawn.
- **ADS-B**: "Hold last good" keeps the last good frame on the charts.

The first three are receiver state and need a command. For the other three,
decide whether the browser can do it alone from data it already gets; if so it
is per-Viewer and needs no command.

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [ ] The three decode options can be toggled, and the page shows the server's state.
- [ ] Amp, Derot and Hold behave as they do in the window.
- [ ] Anything done in the browser alone is noted here with the reason.

## Comments
