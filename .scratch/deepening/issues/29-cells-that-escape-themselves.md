# 29 - Table cells that are text until the page writes them

Status: resolved

## What to build

`renderRows()` took finished HTML, so each view escaped its own text or did not,
and eight views each kept a signature to avoid rebuilding a row under a click.
Hand it values and colours instead: `web/lib/table.js` escapes them, and leaves
the rows alone when nothing they show has changed.

## Comments

Done in 0.95.2.

- **FM drew radio text and station names as HTML.** With `<img>` in all three,
  `check-web-layout` counted three images on the page before and none after. Any
  station in range could have run script in the page. Shown with a made-up
  message, not off the air.
- `cell()`, `labelRow()`, `markerPill()`, `chartCell()` and `setMarkup()` are
  the whole of it. A cell that is markup says so, with `html`: one does, LTE's
  5G column.
- **The PPM field on Settings was written over while it was typed in**, four
  times a second. It is left alone now while it has the focus.
