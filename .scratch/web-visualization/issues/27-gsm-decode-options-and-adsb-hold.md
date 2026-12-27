# 27 - GSM decode options and the ADS-B hold

Status: resolved, 2026-12-27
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

- [x] The three decode options can be toggled, and the page shows the server's state.
- [x] Amp, Derot and Hold behave as they do in the window.
- [x] Anything done in the browser alone is noted here with the reason.

## Comments

**2026-12-27, resolved.** `gsm filter|fncfo|trellis on|off` and `adsb hold on|off`. The buttons show what
`gsm_state` and `adsb_state` say is in use, not what was pressed.

**In the browser alone: Amp and Derot.** They change only the drawing. The
`gsm_scatter` message now carries both representations with the bit each
colours its points by, 3.5 KB four times a second, so each page switches for
itself.

**Not in the browser alone: Hold.** The page gets a trace four times a second,
so it would miss most good frames, and it would have none to show when Hold was
first pressed. The server keeps the last good frame already.

Two differences from the window went with it. The page drew the constellation
on the unit circle, where the window starts with amplitude, and in one colour.
And it had no line saying which Mode S frame the charts show, so Hold would have
been invisible. The scaling and that line are now worked out once, in the view
models, and the window draws from them too.
