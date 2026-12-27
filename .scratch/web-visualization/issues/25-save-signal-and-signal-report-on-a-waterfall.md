# 25 - Save Signal and Signal Report from a browser waterfall

Status: resolved, 2026-12-27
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

- [x] Both actions work on the Scope and on every decode view with a waterfall.
- [x] The report shows the same fields and values as the window for the same snapshot.
- [x] A row older than the ring buffer holds is refused in words.
- [x] A signal clicked before a retune is analysed at its own frequency.

## Comments

**2026-12-27, resolved.** `signal open <hz> <row>`, `signal save`, `signal report` and `signal close`.
`<row>` is the timestamp the row came with, so a page that is behind or has
missed rows still names the right moment.

The two seconds are taken when the menu opens and held (`signal_pick.{h,c}`,
`check-signal-pick`), not when the choice is made. Deciding slowly, or a retune
meanwhile, no longer changes what is analysed or saved, in the window or in a
browser. The report is a list of lines built once, and both draw that list. It
travels in `receiver_state`, and only the page that asked shows it. A row the
ring has lost is refused with its age and how far back the samples go; the
window used to answer with the oldest samples it had.

Run on the B210, which found two faults the window had too:

- a retune on a receiver that retunes live (the B210) never told the ring, so
  a saved signal was labelled with the start-up frequency and could hold
  samples from two tunings. The ring now follows every retune.
- the B210 delivers about 50 ms of exact zeros after a retune, and the carrier
  search started there and found nothing. They are skipped.

An envelope too weak to measure now says so. It read 0.000, which is a carrier.
