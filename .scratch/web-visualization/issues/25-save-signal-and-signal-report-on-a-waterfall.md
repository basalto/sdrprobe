# 25 - Save Signal and Signal Report from a browser waterfall

Status: ready-for-agent
Blocked by: 23, 24
Raised 2026-12-26, comparing the window's controls with the browser's.

## The gap

Right-clicking a waterfall in the window offers **Save Signal (2.0 s)** and
**Run Signal Report** for the frequency and age under the pointer. The browser
has neither.

The command needs a frequency and an age. The browser's rows can lag or be
dropped, so derive the age from what a row is stamped with, not from its pixel
position alone, and allow for a retune since: the snapshot records its own
tuning. State lives in `struct gui` (`wf_menu`) today and must move to where
the server can reach it.

The menu goes in `web/lib/freqchart.js`, so every waterfall gets it once.
Saving follows ticket 23: server only, path reported.

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [ ] Both actions work on the Scope and on every decode view with a waterfall.
- [ ] The report shows the same fields and values as the window for the same snapshot.
- [ ] A row older than the ring buffer holds is refused in words.
- [ ] A signal clicked before a retune is analysed at its own frequency.

## Comments
