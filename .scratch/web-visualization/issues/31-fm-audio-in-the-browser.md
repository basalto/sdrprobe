# 31 - FM audio in the browser

Status: resolved, 2026-12-27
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

- [x] ADR-0027 is amended and the new term is in `CONTEXT.md` before the code.
- [x] Play and Stop work, and nothing is sent to a Viewer that is not listening.
- [x] Audio meets the dropout and delay figures ticket 30 set.
- [x] Retuning and stopping leave no stale sound, and a slow listener does not delay other streams.

## Comments

**2026-12-27, resolved.** Play and Stop are on the browser's FM tab. Subscribing to the new `fm_sound`
stream is the request, so nothing goes to a page that has not pressed Play.

- **ADR and term first.** ADR-0027's amendment of today, and "Sound stream" in
  `CONTEXT.md`, went in before this code.
- **Ten minutes live** on the B210 at 89.5 MHz, page in headless Chromium,
  sound turned to zero: 9148 pieces, no gap, and the least left waiting was
  88 ms of the 300. The link had dropped nothing on any stream by the end of
  the ten minutes.
- **Retune and stop.** A retune silences what was scheduled and drops what was
  queued; Stop or leaving the tab closes the sound and unsubscribes.
- **A listener that stops reading** loses its own sound, two seconds at a time.
  Another page got all 2000 State updates meanwhile (`check-viewer-link`).

`web --file` is paced now. The blocks lost before the link (ticket 39) are
still heard as a 65 ms skip about once a minute. Not tried from a second
computer or over Wi-Fi.
