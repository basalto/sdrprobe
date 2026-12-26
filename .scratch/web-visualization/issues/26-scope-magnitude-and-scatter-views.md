# 26 - The Scope's magnitude and scatter views

Status: ready-for-agent
Raised 2026-12-26, comparing the window's controls with the browser's.

## The gap

The window's Scope has three views: magnitude, spectrum and scatter. The
browser draws only the spectrum with its waterfall.

Each needs a stream sent only while subscribed; reduce on the server, since
raw I/Q does not cross the link (ADR-0027). Check what `scope_view_model`
already carries before adding to it, and mind the block budget: ticket 09 is
still open on whether subscriptions drive computation.

It is a **scatter** view, never a constellation (`CONTEXT.md`).

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [ ] A selector switches between the three views, and the choice survives a tab change.
- [ ] Magnitude and scatter show the same data as the window on one capture.
- [ ] Neither stream is sent while its view is not showing.
- [ ] The added bandwidth is measured and recorded here.

## Comments
