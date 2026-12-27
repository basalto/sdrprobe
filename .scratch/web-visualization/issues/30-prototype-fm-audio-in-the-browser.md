# 30 - Prototype: FM audio in the browser

Status: resolved, 2026-12-27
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

- [x] Each question above has a measured answer under `## Answer`.
- [x] It recommends an ordering and buffering rule for the ADR-0027 amendment, or recommends declining.
- [x] No prototype code reaches the main branch.

## Answer

**Yes: build it.** The browser plays the station without audible gaps in the
stream, 0.3 s late. The code was on the branch `prototype/fm-audio`, with the
measuring scripts in `prototype-audio/`.

Measured 2026-12-27, with the page in headless Chromium playing silence to a
real sound card, and the waterfall and state streams running beside it.

| run | listeners | time | pieces lost on the link | blocks lost before the link |
|---|---|---|---|---|
| B210, 89.5 MHz, loopback | 1 | 600 s | 0 | 10 |
| capture, served on the LAN address | 2 | 600 s | 0 and 0 | 13 and 11 |

**Smallest clean buffer.** Dropouts in ten minutes, by delay. The first three
columns play every piece at the rate it says; the last three replay the same
arrival times with the small stretch below.

| delay | B210 | LAN 1 | LAN 2 | B210, stretched | LAN 1, stretched | LAN 2, stretched |
|---|---|---|---|---|---|---|
| 50 ms | 10 | 12 | 11 | 15 | 15 | 13 |
| 100 ms | 6 | 7 | 6 | 7 | 5 | 4 |
| 150 ms | 4 | 5 | 4 | 0 | 2 | 1 |
| 200 ms | 3 | 3 | 3 | 0 | 1 | 0 |
| 300 ms | 2 | 2 | 2 | **0** | **0** | **0** |
| 500 ms | 1 | 1 | 1 | 0 | 0 | 0 |

A bigger buffer alone does not cure it, because of the next point. The page
itself recorded 2 dropouts in each run at 300 ms without the stretch. The
stretched columns are calculated from the recorded arrivals, not played.

**Drift.** The sound card ran 2 to 5 ppm from the computer's clock. The sound
arrived about 1000 ppm slow, and nearly all of that is lost blocks: about one
a minute, 65 ms each. So the buffer drains until it empties. Changing the
length of each piece by at most 0.5% holds the delay.

**Those lost blocks are the limit.** A lost block is a 65 ms skip that no
buffer on the link can repair, about once a minute. With an FM listener the
serving loop is busy 40 to 50 ms of each 65.5 ms block, and a pause over the
rest loses one. Polling the link every 5 ms instead of 20 changed nothing (17
lost against 17 in 420 s, two servers side by side). Filed as ticket 39.

**Autoplay and plain HTTP.** An audio context opened without a click stays
suspended; opened from one it runs. On loopback the page is a secure context
and has AudioWorklet. On `http://<LAN address>` it is not and does not, while
plain buffer sources work on both. The odd rate (49951.22 Hz) is accepted.

**Other streams.** Nothing was dropped on any of them, in any run. The link
carried 2.8 Mbit/s for each listener with sound and waterfall together. The
second listener cost no CPU that showed (66% with one and with two).

**Not measured.** No second computer took part: the LAN runs used the LAN
address, but that traffic never leaves this machine. Wi-Fi may stall for
longer than anything seen here.

**Found on the way.** `web --file` played a capture unpaced, a third faster
than real time, because `run_headless()` made the file reader wait for the loop
whether or not anybody was watching. Fixed with ticket 31.

### The rule recommended for ADR-0027

- One queue per listener, in order. A new piece never replaces an unsent one.
- The queue is bounded. When it is full, or the receiver is retuned, all of it
  goes and the stream carries on from the newest piece.
- Subscribing is the request. No new command.
- The page plays 0.3 s behind, stretching each piece by at most 0.5% to stay
  there, with plain buffer sources.

## Comments

**2026-12-27, resolved.** The answer is above and recommends building, so ticket 31 goes ahead. The
prototype was on `prototype/fm-audio` (97521df, branch deleted 2026-12-27).
