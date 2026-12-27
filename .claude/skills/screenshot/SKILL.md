---
name: screenshot
description: Photograph the browser Viewer's tabs as PNGs and read them back. Use when a change touches a view, chart, panel or layout, when checking that something renders, or when asked what a screen looks like.
---

# Seeing the page

```sh
make screens                          # every tab, into build/screens/, ~2 min
make screens NAMES="gsm gsm-charts"   # the ones the change touched
make screens SCREEN_W=1024 SCREEN_H=600 NAMES="calibration"
```

Then Read the PNG, and say what is on it: the picture is not in the
conversation for anyone else.

It starts `./sdrprobe web` over a capture and a headless Chromium at it, so it
needs `node` and `chromium` and no receiver or display. The names are
`spectrum magnitude scatter survey gsm settings calibration help adsb lte fm
tetra srd`, and `-charts` after each of the six decoders.

**Look at the tabs your change touched, and at their neighbours.**

## A state no recipe has

```sh
node scripts/screens.mjs --out /tmp/shots --tab fm --click fm-charts --wait 12 \
    --serve "--file testfiles/fm_rds_tsf.bin --sample-rate 2048000 --frequency 89.5M"
```

`--serve` is what the server is started with, so it can name another capture
or a live receiver. `--click` takes the ids of the controls to press, in
order. A state worth looking at twice belongs in `RECIPES` in that script.

A survey, a scan and a calibration need a live receiver, and a capture shows
only how they look empty. `scripts/web_layout.mjs` renders such states from
made-up messages: that checks their text, not their looks.

## What a picture catches that a check cannot

`check-web-layout` measures boxes and reads text. These all shipped, and all
were plain in a picture:

- **A chart with nothing in it.** The LTE primary-sequence chart was empty on
  every cell ever found, because a later stage cleared what the search had
  drawn. The check saw a canvas of the right size.
- **A chart full from edge to edge.** The GSM correlation was scaled by the
  signal's own power and drawn on a scale of one.
- **Two things in the same place.** They agree about where they are.
- **A control offering what cannot work**, or its explanation left behind when
  the control is hidden.
- **Text that is wrong rather than misplaced.**

## The commonest fault: a correct decision nobody consumes

The decision is right, the value reaches the drawing, and the drawing ignores
it, so the code reads correctly at both ends and does nothing in the middle.
**Before believing a value is used, find its consumer**: search for the field,
not for the function that sets it. Then make it unrepresentable: one function
that both the drawing and the click call beats two correct copies.

## When something "does not work", instrument the funnel

Which stage stops is the diagnosis. The headless paths print one line per
stage; add the line where one is missing. A capture decoding correctly while a
live station reads nothing halves the search, but **know what the headless run
does not rule out**: file playback is lossless and unpaced, and a receiver
gives neither guarantee.

## A picture to see it, headless to read it

A picture answers *did it draw, and does it look right*. For **values** the
headless paths are exact and already asserted by `check-pipelines`:
`--decode`, `--survey`, `--lte-scan`. A misread digit looks like a decode bug.

## The window

`./sdrprobe-gui --view gsm --duration 8 --screenshot /tmp/shot.png` still
writes a window's last frame, and needs a graphical session.
