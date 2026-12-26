# 20 - Tuning controls on the FM, SRD and ADS-B views

Status: ready-for-agent
Raised 2026-12-26, comparing the window's controls with the browser's.

## The gap

Reaching a frequency from these views means panning or going to the Scope.

- **FM**: no frequency field. `fm_tune()` is already in `src/runtime/`; the
  window's 76-108 MHz bound is inline in `view_fm.c`.
- **SRD**: no centre field, no step arrows, no "Retune to 434 MHz".
  `srd_tune_arrow()` and `srd_tune_step()` are already in the runtime.
- **ADS-B**: no "Retune to 1090 MHz" for a receiver that has moved off it.

A generic `tune` already exists, but FM's `fm_tune()` and SRD's arrow do more
than set a frequency, so check what plain `tune` skips before reusing it.
Spell typed frequencies the way the Scope's centre field already does.

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [ ] FM and SRD take a typed frequency on Enter, and refuse a bad one in words.
- [ ] The SRD arrows step half a span and stay inside 430-440 MHz.
- [ ] The SRD and ADS-B retune buttons appear only when off frequency with a live receiver.
- [ ] On a capture the controls are absent or refused, not silently dead.

## Comments
