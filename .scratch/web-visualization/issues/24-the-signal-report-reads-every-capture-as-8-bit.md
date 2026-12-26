# 24 - The signal report reads every capture as 8-bit

Status: ready-for-agent
Raised 2026-12-26, comparing the window's controls with the browser's.

## The fault

`run_signal_report()` (`src/gui/overlay_signal_report.c`) converts its ring
buffer snapshot with a profile built on the spot:
`device_profile_rtlsdr("probe", DEVICE_TUNER_R820T, NULL, 0)`. That is unsigned
8-bit, 2 bytes per pair. The snapshot carries its own `format`,
`bytes_per_pair` and `full_scale`, and the first two are ignored, so a 16-bit
receiver such as the B210 should have its samples misread and still get a
confident report. Found by reading and **not yet reproduced**.

The window has this today; it is here because ticket 25 would carry it to the
browser. Fix it by converting with the snapshot's own container.
`build/testfiles16/` holds the same signals in both containers.

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [ ] A check fails before the fix: one signal in 8- and 16-bit containers gives one report.
- [ ] No receiver profile is invented in the report path.
- [ ] The conversion and analysis step is callable without a window, ready for ticket 25.

## Comments
