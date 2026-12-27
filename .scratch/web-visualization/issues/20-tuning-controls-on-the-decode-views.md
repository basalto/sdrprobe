# 20 - Tuning controls on the FM, SRD and ADS-B views

Status: resolved, 2026-12-27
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

- [x] FM and SRD take a typed frequency on Enter, and refuse a bad one in words.
- [x] The SRD arrows step half a span and stay inside 430-440 MHz.
- [x] The SRD and ADS-B retune buttons appear only when off frequency with a live receiver.
- [x] On a capture the controls are absent or refused, not silently dead.

## Comments

**2026-12-27, resolved.** `fm tune <hz>`, `srd tune <hz>`, `srd up`,
`srd down`, `srd home` and `adsb home`, from one table in `viewer_command.c`
that later controls add rows to. The refusals are
`src/runtime/decode_controls.c`, with a check of their own
(`check-decode-controls`): each control acts only while its view is the screen
that is up, because it moves a receiver that view has borrowed.

Plain `tune` skips what `fm_tune()` does after moving: the last station's name,
bits and audio stay. The Band II rows used it and had that fault; they send
`fm tune` now, which also ends a scan. FM's 76-108 MHz bound is in `fm_scan.h`
and the window reads it there.

`receiver_state` carries `live`, so a page can tell a capture from a receiver.
On a capture the fields are not shown. A field takes "948.4" or "948.4M"
(`web/lib/tunefield.js`, shared with the Scope); anything else is sent as typed
and the server's refusal is shown.

Run on the B210 in a real browser.
