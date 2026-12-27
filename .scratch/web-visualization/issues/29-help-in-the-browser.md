# 29 - Help in the browser

Status: resolved, 2026-12-27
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

- [x] Every tab has help covering its controls and the chart gestures.
- [x] It names no control the browser lacks.
- [x] It opens and closes without disturbing the receiver or a running scan.

## Comments

**2026-12-27, resolved.** A Help button at the end of the tab bar covers the view that is up: its
controls, its charts, the gestures, and the right-click menu. It is
`web/help.js`, one table keyed by view.

`check-web-layout` holds both directions of the second criterion: every button,
field and menu of a view must be in its help, and every control the help names
must be on the page and carry that label. A control added without help fails.

It is page-local and sends nothing. While it is open its keys stop there, so
an arrow key scrolls the text and does not pan the chart behind it, which could
have retuned the receiver.
