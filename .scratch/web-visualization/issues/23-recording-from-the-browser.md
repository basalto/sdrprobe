# 23 - Recording from the browser

Status: ready-for-agent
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

- [ ] All four views can record, and the sidecar matches one made in the window.
- [ ] The page shows recording, then the saved path or the reason it failed.
- [ ] A second request while recording is refused in words.
- [ ] SRD auto-save can be switched on and off, and shows its state after a reload.
- [ ] An out-of-range duration is refused by the server, not only by the page.

## Comments
