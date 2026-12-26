# 30 - Prototype: FM audio in the browser

Status: ready-for-agent
Raised 2026-12-26, comparing the window's controls with the browser's.

## The question

Can the browser play a tuned FM station without audible gaps, and with what
delay? The server already demodulates it at about 50 kHz stereo. As 16-bit
samples that is roughly 200 KB/s per listener, against about 500 KB/s for the
link today (calculated, not measured).

It does not fit the current rules. A State update may be replaced by a newer
one (ADR-0027), which makes sound skip, and the acquisition slot may drop
blocks (ADR-0002).

This is throwaway code on a `prototype/` branch, driven by
`testfiles/fm_rds_tsf.bin` and then a live receiver. The capture loops every
three seconds, so its seam is not a dropout.

## What to measure

- dropouts over ten minutes, on loopback and over the LAN;
- the smallest buffer that stays clean, and the delay it costs;
- drift between the receiver's clock and the sound card's;
- what autoplay rules require, and whether plain HTTP on a LAN address limits
  the audio APIs available;
- the effect on the other streams, and with two listeners.

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [ ] Each question above has a measured answer under `## Answer`.
- [ ] It recommends an ordering and buffering rule for the ADR-0027 amendment, or recommends declining.
- [ ] No prototype code reaches the main branch.

## Comments
