# 23 - Recording from the browser

Status: resolved, 2026-12-27
Raised 2026-12-26, comparing the window's controls with the browser's.

## The gap

The window records from GSM, LTE, ADS-B (2 s) and SRD (a typed duration), and
SRD can auto-save. The browser has no command for any of it, although
`CONTEXT.md` already names a recording as a Viewer command.

`start_capture_record()` and `start_record()` are in the runtime.
`srd_record_seconds()` validates the duration, and `srd.auto_save_staging` is
what the runtime reads for auto-save.

## Decided

**Server only.** The file goes to `captures/` on the machine with the receiver;
the browser shows progress, the path and any failure. **Declined:** downloading
a capture. No raw I/Q crosses the link (ADR-0027).

A browser can be another device on the LAN, so the client never supplies a
path or a file name, and the duration is bounded by the server.

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [x] All four views can record, and the sidecar matches one made in the window.
- [x] The page shows recording, then the saved path or the reason it failed.
- [x] A second request while recording is refused in words.
- [x] SRD auto-save can be switched on and off, and shows its state after a reload.
- [x] An out-of-range duration is refused by the server, not only by the page.

## Comments

**2026-12-27, resolved.** Commands: `gsm record`, `lte record`, `adsb record`, `srd record [seconds]` and
`srd autosave on|off`, each refused unless that view is the screen that is up.
They call the recorder the window's buttons call, so the sidecar is the same
one. No command carries a name or a path, and the parser refuses a duration
outside 0.1 to 30 s.

`receiver_state` carries `recording`: whether one is under way, its length,
where it went and what was wrong with it. The page shows it as one line under
the tab bar on every tab. A recording that stops short, because the disk filled
or a write failed, says so there; before, only stderr did. `srd_state` carries
`auto_save`.

Run on the B210 in all four views, with a second request and a 99 s request
both refused. That run also found that the page had outgrown a kernel send
buffer: a browser slow to read it was sent part of a script and then nothing.
It is sent as the socket takes it now, and `check-viewer-link` reads it slowly.
