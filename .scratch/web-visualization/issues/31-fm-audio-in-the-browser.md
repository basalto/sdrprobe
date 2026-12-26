# 31 - FM audio in the browser

Status: needs-info -- waiting on ticket 30's measurements
Blocked by: 30
Raised 2026-12-26, comparing the window's controls with the browser's.

## The gap

The window plays a tuned FM station and the browser cannot. The sound path
(`fm_play()`, `update_fm_audio()`) is in `view_fm.c` against raylib's audio
device.

Ticket 30 decides the design. If it recommends building, **amend ADR-0027
first**: audio is ordered and must not be silently replaced, which makes it
neither a State update nor a Viewer command. That needs a name in `CONTEXT.md`
too.

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [ ] ADR-0027 is amended and the new term is in `CONTEXT.md` before the code.
- [ ] Play and Stop work, and nothing is sent to a Viewer that is not listening.
- [ ] Audio meets the dropout and delay figures ticket 30 set.
- [ ] Retuning and stopping leave no stale sound, and a slow listener does not delay other streams.

## Comments
