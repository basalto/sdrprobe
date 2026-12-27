# 26 - The Scope's magnitude and scatter views

Status: resolved, 2026-12-27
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

- [x] A selector switches between the three views, and the choice survives a tab change.
- [x] Magnitude and scatter show the same data as the window on one capture.
- [x] Neither stream is sent while its view is not showing.
- [x] The added bandwidth is measured and recorded here.

## Comments

**2026-12-27, resolved.** Magnitude, Spectrum and Scatter buttons on the Scope. The choice belongs to the
page, not the server: it changes what is subscribed and drawn and nothing about
the receiver, so two pages can look at different charts. `+`, `-` and `0` (and
the buttons) work on whichever chart is up, with the window's starting scales
and steps.

Two streams, `magnitude` and `scatter`, one message per sample block. Magnitude
is the peak of each of 1024 bins, by the function the window uses, with the
block's minimum, mean, maximum and length. Scatter is 1024 evenly spaced points
where the window draws 4096: the same picture, thinner. Neither is computed
unless a page subscribes (`viewer_link_wanted()`).

Bandwidth at 2 MS/s, 15.26 blocks a second: magnitude 4136 bytes a block,
505 kbit/s; scatter 8212 bytes, 1.0 Mbit/s. They replace the spectrum and its
waterfall, which are 24.6 KB a block and 3.0 Mbit/s, so either view costs less
than the default one. Read on the B210: 541 kbit/s with the magnitude up,
everything included.

Compared with the window over `fm_rds_tsf.bin`: same ring in the scatter, and
the same trace, off the top of the default 0 to 64 scale in both.
