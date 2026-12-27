# The browser is the only live interface

## Status

accepted

## Context and decision

The program had two live interfaces over one core: a desktop window drawn with
raylib, and the browser Viewer (ADR-0027). By v0.69.0 the Viewer did what the
window did, apart from a short list of conveniences, and it did it from another
room and on a machine with no display.

Keeping both meant doing each screen twice. Every view had a drawing in C and
one in JavaScript, and the two had already come to disagree about colours,
wording and which numbers they showed.

**The window is removed in 0.70.0.** There is one program, `./sdrprobe`. Run
bare it is `web`: it serves on loopback and opens a browser. `headless` prints
to stdout as before. v0.69.0 is the last version with the window, and is
tagged for whoever needs it.

## Considered options

- **Keep the window and stop adding to it.** It costs least today, and leaves a
  second interface that drifts further from the first until nobody can say
  which is right.
- **Keep only the window.** It cannot be watched from elsewhere, and needs a
  graphics stack on the machine beside the antenna.
- **Wait until the Viewer matches it in every detail.** What was missing is
  written down and none of it stops anybody working. Waiting would have meant
  carrying both for the sake of the smallest items.

## Consequences

- Building needs a C compiler, `librtlsdr` and Python; no raylib and no
  `vendor/`. `check-no-graphics` keeps it so.
- **A browser is needed to look at anything live.** On a machine without one,
  use `--no-browser` and a tunnel, or `headless`.
- **What was lost** is in `.scratch/web-visualization/issues/`: keyboard
  shortcuts (42), a start and an end for the Scope (43), dragging to zoom (44),
  allocation shading and some constellation colours (45), a 256-row ADS-B log
  (46), a waterfall that survives a retune (47), claiming an old correction
  without a restart (48), and small readouts (49).
- **The startup form is gone** (ADR-0024). Nothing asks where the receiver is
  before a session begins.
- **Nine flags are refused by name**: `--screenshot`, `--analysis`, `--zoom`,
  `--fm-play`, `--fm-scan`, `--survey-band`, `--survey-bands`, `--startup` and
  `--no-startup`. A flag that did nothing would leave a script believing it
  had worked. `--view` stays, and names the tab the browser opens on.
- A drawing fault can only be seen in a browser, so the check that looks for
  one needs node and Chromium, and reports a skip where they are missing.
- `gui/` leaves the layers (ADR-0028), and ADR-0007 is superseded.
