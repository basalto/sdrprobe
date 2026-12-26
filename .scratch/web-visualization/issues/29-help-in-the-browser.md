# 29 - Help in the browser

Status: ready-for-agent
Raised 2026-12-26, comparing the window's controls with the browser's.

## The gap

The window's Help (`H`) explains each screen. The browser has none, and its
gestures differ: dragging pans here, where in the window it selects a region
to zoom.

Write it for the browser rather than copying the window's text, which names
keys and buttons that do not exist here. Shared explanations of what a
measurement means may be reused. It is best done after tickets 19 to 23, so it
describes controls that exist.

**Declined:** the window's letter and number shortcuts. Tabs and buttons
already do that work.

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [ ] Every tab has help covering its controls and the chart gestures.
- [ ] It names no control the browser lacks.
- [ ] It opens and closes without disturbing the receiver or a running scan.

## Comments
