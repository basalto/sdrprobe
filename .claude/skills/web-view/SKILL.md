---
name: web-view
description: Build or change a view in the browser Viewer (web/). Use when adding one of ticket 07's remaining views, editing web/views/*.js, web/lib/*.js, viewer.js, wire.js or viewer.html, changing what a Viewer stream carries, or when a browser panel does not look or behave like the window's.
---

# The browser Viewer

`web/` is a second reader of the same measurements the raylib window draws.
ADR-0027 keeps the window primary, which makes it the thing a web view is a
view *of* — not a separate product with its own opinions.

One view is still to come (LTE — ticket 07); GSM, ADS-B, TETRA and SRD
landed 2026-09-27, so everything below has now been done five times past FM.

## Ask before deciding

**When a choice here has more than one defensible answer, ask — with the
options spelled out — rather than picking and reporting.** Several of the
decisions below were made once, wrongly, and redone:

- The FM view was first built with its own arrangement (a chart, then
  stacked panels) instead of mirroring the window's. It had to be redone.
  The question "how closely should this match the window?" has at least
  three real answers and the operator holds it, not you.

Ask with `AskUserQuestion`, one question per turn, concrete options, a
preview where a layout is being chosen. Questions worth asking rather than
answering yourself:

- **Fidelity.** Mirror the window's arrangement, adapt it for a browser, or
  reproduce it pixel-for-pixel? (Default, and what FM settled on: mirror
  it.)
- **What travels.** A measurement the window computes while drawing — does
  it move into the view model, or stay window-only?
- **A new stream, or a field on an existing one.** Cheap either way; the
  answer decides whether `wire.js` changes.
- **What a panel does when it does not fit.** Scroll inside itself, drop
  rows, or shrink the chart?

Do **not** ask about anything this file already settles. Re-asking a
decided question is its own kind of noise.

## The shape of a view

One file in `web/views/`, exporting exactly one name, built by an IIFE:

```js
const GsmView = (function () {
  let els = null;
  function elements() { /* memoised getElementById, see below */ }
  return {
    id: 'gsm',          // the `view <id>` command, and the DOM id suffix
    label: 'GSM',       // the tab button's text
    streams: ['gsm_state'],   // beyond receiver_state/link_health
    markup: '...',            // the panel's HTML, mounted by the shell
    render(msg) { /* draw from what wire.js decoded */ },
    resize() { /* match canvas backing stores to their laid-out boxes */ },
  };
})();
```

**The IIFE is not decoration.** Every file under `web/` is concatenated into
one `<script>`, so a top-level `const` is a global shared with every other
file. The first draft of `scope.js` and `survey.js` both declared `let els =
null;` at top level — a straight collision the moment two view files exist.
Only the returned object's name may escape.

**`elements()` must be lazy.** `markup` is not in the document when a view
file runs: `viewer.js` is concatenated last and inserts it at
`mountViews()`. A `getElementById` at top level returns null.

### Layer rules (ADR-0007, restated for JavaScript)

- `web/lib/` takes **plain data and geometry** — a context, an array, a rect,
  a style. It never sees a socket, a message, a stream name or a view.
  Today: `format.js`, `chart.js` (`dbfsToY`, `plot`, `colorFor`,
  `fitCanvas`, `measure`), `waterfall.js`, `table.js` (`renderRows`), and
  the shared controls: `tunefield.js`, `record.js`, `signalmenu.js`,
  `scanchart.js`, `scopecharts.js`, `sound.js`. Look there before writing a
  control; `escapeHtml` is in `format.js`. A drawing there takes plain data;
  a shared control may also call `sendCommand`, and nothing else of the
  shell's.
- `web/views/` never opens a socket and never names a message type.
- `web/viewer.js` owns everything that is not drawing: the socket, the
  reconnect, ADR-0027's generation rule, the registry, tab routing, the
  subscription, the health footer. It is the only file that reads
  `wire.js`'s constants.

## Adding a view: which files, and no others

Three, and the prediction is worth holding yourself to:

1. `web/views/<name>.js` — the module.
2. `web/viewer.js` — one entry in `VIEWS`.
3. `scripts/embed_web.py` — one entry in `JS_ORDER`, which is deliberately
   explicit rather than a glob.

A **fourth** file is a signal, not automatically a fault. FM touched
`wire.js` because it added a *binary* message type. A view whose state is
JSON needs nothing there — every JSON message is already `kind: 'state'`.
If you are editing `viewer.html`, stop and ask whether it belongs in the
view's own markup instead; FM keeps its colours and its flex layout inline
for exactly this reason.

**The prediction held for GSM**: exactly those three, no `wire.js`, no
`viewer.html`. What it does *not* cover, and did not claim to, is the C side
(four more files: the model, its builder, its check and the wire) or the
tooling -- GSM also taught `scripts/viewer_client.py` to print `gsm_state`
and `scripts/web_layout.mjs` to drive a non-FM capture. Count the page's
files against the three; those others are their own thing.

## Adding a control

- **The command** goes in the action table in `src/server/viewer_command.c`,
  and `check-viewer-command` is extended with it. A control that only moves a
  reader's own cursor needs no command (see "who owns a selection" below).
- **Every control needs an entry in `web/help.js`**, as `[name, text, ids]`.
  `check-web-layout` fails on one without.
- **A button** uses `TOOL_BUTTON` for its style and, if it is a switch,
  `setSwitch(button, on)`.
- **A list to pick from is a `<select>`, not a `<datalist>`.** A datalist
  filters by what the field already holds, so a filled field offers one entry.
- **`hidden()` on a view** is called when the reader leaves its tab. FM stops
  its sound there.
- **In `web_layout.mjs` a hidden panel measures zero.** Call
  `selectView(view, true)` and wait about 600 ms before measuring it.

## The C side is where a decision belongs

**Look for what the window computes and throws away.** Three of the four
migrated views turned one up. FM computed its multiplex spectrum only when
a drawing toggle was on, so the stream published nothing under `server`.
GSM decided four SCH sentences and three BCCH ones inside `DrawText`.
TETRA's session reported `rate_unsupported` in its event every block and
`update_tetra()` **discarded it**, so the window could not say why a wrong
sample rate decoded nothing while the headless path printed it. A field a
view model needs and cannot source is usually a fact the window already had
and dropped.

**A web view must not compute anything the window decides.** If a view
needs a field the view model does not carry, add it to the view model,
where `check-*` can reach it (ADR-0012) — never to the JavaScript.

The pattern, as FM did it:

- **The contract and the builder live in different layers** (ADR-0028):
  `src/model/<tech>_view_model.h` is plain fields, no raylib type, no I/O;
  `src/runtime/<tech>_view_model.c` is the builder, where reading
  `struct app` is allowed and expected. `check-<tech>-view-model` links
  `-lm` alone with no raylib flags -- all five do now, FM included.
- **Build it from the state it reads, not from `const struct app *`.** The
  builder takes the two or three structs it is about; the suite then sets
  those rather than filling nine megabytes.
- **`check-layers` will refuse a model that reaches up.** GSM's header
  wanted `SCAN_ARFCN_LAST` from `runtime/scan_plan.h` and could not have
  it. The idiom for that is `input_route.h`'s: mirror the constant in the
  model, and have the builder -- which sees both -- assert at compile time
  that they still agree, so a band that grew is a build error rather than a
  truncated chart.
- **Anything the drawing *chose*** — which of several sentences, which
  emphasis, which mark — moves into the model as a value.
  **The test for this is "would a second implementation get it right?", and
  the answer is usually no.** LTE's four were: the crystal error in ppm (the
  hertz are on the wire too, and dividing by the wrong frequency is a
  plausible browser-side mistake); the PHICH's one sentence over two fields;
  the scan's progress line, which the *confirmation pass* writes differently
  because the sweep's would sit at 100% and read as a scan that had hung;
  and the four notes an empty scan table gets, where "nobody pressed Scan"
  and "everything found was withdrawn on its second look" are different
  answers about the band. None of the four is arithmetic. All four are a
  choice somebody made once and a reader acts on.
  `fm_view_model_reading()` picks one of five sentences and a
  `enum fm_reading_tone`; the drawing only picks a colour for a verdict it
  was handed. `survey_mark_of()` (`src/model/survey_mark.h`) is the same idea for the
  survey, and `gsm_sch_reading_name()` the same again.
  **A whole panel of sentences is one decision too, carried as a list.** The
  survey's Selected-candidate panel was ~150 lines of `DrawText` deciding which
  sentences to show, in what order, at what emphasis -- too much to carry as
  named fields. `survey_detail_view_build()` builds it as a
  `struct survey_detail_line[]` (text, indent, a tone keyed by name), the window
  renders the list and the browser renders the same list, and `draw_detail()`
  decides nothing. When a panel's *structure* is the decision, model the list,
  not the fields. (Keep the builder's name-mapping, e.g.
  `survey_detail_tone_name`, a `static inline` in the model header so the wire
  writer needs the header, not the builder's whole translation unit and its
  deps.)
- The window's own drawing then reads the model too, so there is one
  decision rather than two that agree today. **This is not optional and it
  is not cosmetic.** All eight views do it as of `web-visualization/16`, and
  converting the last four turned up **eleven** places where the two readers
  had already come apart -- not one of them hypothetical. If you add a view
  model and leave the window reading `struct app`, you have written the bug,
  not avoided it.

**Six shapes a decision hides in.** Every one of these was found in this
repository, by converting a view that looked finished:

1. **A sentence chosen from several.** Every view had one, and in three of
   four the browser had grown a *different* sentence for the same state.
2. **A byte offset or a protocol constant written into a drawing.** SRD
   twice, one of them four lines below a comment recording that it had
   already happened once and been fixed -- and spelled *wrongly* the second
   time, checking two bytes where the shared function checks three.
3. **A ternary chain whose last branch is doing duty as its fallback.** A
   frame of no kind came out labelled `GENERIC`, because that is where the
   chain ended.
4. **A field the model already carries and the window ignores.** TETRA's
   `rate_supported`: the browser drew the diagnosis and the window drew "no
   identity yet (lock 0.00)", which is a claim about the air where the true
   claim is about the receiver.
5. **A verdict drawn as a colour.** ADS-B's and LTE's funnels went amber on
   a comparison written inline -- invisible to anything that does not read
   pixels, and re-derived browser-side where it was derived at all.
6. **Two different facts under one caption.** LTE's header printed the
   *picker's* band under a caption promising the band the **tuning** is in.

**A blocker quoted from another ticket's measurement is a number about
something else until somebody checks what it measured.** Tickets 07 and 14
deferred the two overlays for two months on "typed input is unsolved, 161
raylib input call sites". That figure is about the seven **views** — panning
a chart, hit-testing a marker — where immediate mode really does entangle
input with layout. The overlays are a form with a commit button:
`handle_settings_input()` only stages and `apply_settings()` applies the set
at once. There was nothing to reproduce, and they took two commits. Before
accepting a stated blocker, check that the measurement behind it is about
the thing in front of you.

**Do not move data just because it is next to a decision.** ADS-B's message
log is 48 rows in the model because that is what the wire can afford every
block (ADR-0027) and 256 in the window. Reading the rows out of the model
while converting the drawing would have cut the screen's scrollback to a
fifth, silently. **A view model built to a wire's budget does not bound the
window.** A loop that formats fields a session already wrote decides
nothing; leave it, and say so in a comment so the next reader does not
"finish" the job.

**A clipped explanation is worse than none.** `sdrgui_text_fit()` truncates,
so a refusal carrying its reason in parentheses came out as "(the channel
filter ne..." at 640 px -- a dangling fragment. Make the claim fit at every
width and let the *why* live where it can wrap: the browser, and the
headless report, which does not truncate at all.

**Guard a `%s` the window does not have to.** `lte_phich_resource_name()`
returns NULL outside the four values its two-bit field can encode, and
`view_lte.c` passes the result straight to `snprintf`. That is unreachable
from the window, because a MIB whose parity passed cannot be outside them —
and reachable in a builder, which a check hands whatever it likes. Every
`*_name()` a model calls needs a fallback for the value its enum does not
cover; this libc prints "(null)" and the standard does not say so.

**A builder takes the state it reads, plus a context struct for what the
view cannot know about itself.** LTE's `struct lte_view_context` carries the
applied tuning, the picker's band *number*, the sweep's candidate frequency,
whether the rate is on LTE's grid, whether there is a receiver at all, and
the clock. Two of those are there specifically to keep the check linking
`-lm` alone: `scan.band` is an *index* into a table that lives in
`lte_dsp.c`, and so is the EARFCN-to-hertz map, so resolving either inside
the builder would drag the whole cell search into the check.

Register the new header in `APP_HDR` and the new rule in `CHECK_UNITS`, and
re-run both audits in `CLAUDE.md`. A suite that is green and never run is
the failure these exist for.

## The wire

- **JSON state stream** (the usual case): add to `enum viewer_stream` and
  `stream_names[]` in `viewer_link.c` (one table, matched by the subscribe
  parser — do not add a hand-written branch), a `viewer_link_publish_*`,
  and a call in `viewer_session.c` gated on `spectrum_updated`. **That gate
  is load-bearing**: publishing every loop iteration measured at 234216
  messages in 10 seconds, because publishing queues rather than sends.
- **Binary array stream**: also a `enum viewer_message_type`, and `wire.js`.
  If the array does not sit on the receiver's own frequency grid, use
  `VIEWER_RANGE_HEADER_BYTES` and `publish_range_binary()` — it carries
  `lower_hz`/`upper_hz` and both the survey sweep and the FM multiplex go
  through it. **Two arrays ride one message** the way a spectrum carries
  average-then-peak: `publish_binary()` takes `array_a` and `array_b`, and
  the FM constellation sends i-then-q that way (one `bins`, two float runs).
- **`stream_names[]` is matched by position.** A name added at the end while
  its enum entry went in the middle subscribed to nothing, silently.
- **Sound is the one stream that is not a State update** (ADR-0027, 2026-12-27).
  `fm_sound` has a queue per listener, is never replaced, and is dropped whole
  on a retune or when full. Do not reach for it for anything a newer message
  makes stale. The page side is `web/lib/sound.js`; `makeContext` is a
  parameter so the gate can hand it a clock that makes no sound.
- **Ask what a page on a LAN address may use.** `http://<LAN address>` is not a
  secure context, so AudioWorklet and WebCodecs are missing there and present
  on loopback, where everything is tried first.
- **Drive a capture the way a receiver runs.** `web --file` played a capture
  a third faster than real time until 2026-12-27; it is paced now, and only a
  headless report still reads a file as fast as it can.
- **A binary type is spelled in two readers, not one.** `wire.js` is the
  browser's; `scripts/viewer_client.py` is the CLI's, and it has **three**
  places to touch — `MESSAGE_TYPE_NAMES`, `RANGE_HEADER_TYPES` (if it rides
  the wider header), and `decode_binary()`'s `array_count` (if it carries two
  arrays). Miss the last and `--stats`/`--count` raise "declares N bins but
  carries 2N"; the FM charts hit exactly that. `run_stats()` also skips a
  text message with no `timestamp_ms` — `command_result`, the reply to the
  `--send` line — rather than aging against a key it does not have.
- **A measurement chart does not have to pace on data.** The FM analysis
  charts are arrays but paced **on time** at a 4 Hz heartbeat
  (`viewer_stream_pacing()` → `VIEWER_PACED_ON_TIME`, a `*_published_at` local
  and `VIEWER_SESSION_CHART_INTERVAL_SECONDS`), because a human reading a
  chart does not need 15 Hz and the audio spectrum recomputes only that often.
  An on-time publish fires on passes with no new block, so its view model
  must **persist across loop iterations** (declared before the `while`, zeroed
  once, rebuilt in the on-data block) rather than being a loop-body local the
  on-data block alone fills — else it reads garbage on a no-block pass. The
  pacing table change makes `check-viewer-session`'s on-time count move, which
  is the check forcing you to say the stream joined that family.
- **A view can swap its own stream set.** `streams` can be a mutable array the
  view rewrites on an internal toggle, calling viewer.js's
  `subscribeToActiveView()` after. FM's "Show charts" does this: the signal
  view subscribes the waterfall, the charts view subscribes the three analysis
  streams and **drops the waterfall** (hidden then, and the page's largest
  stream), so the swap is close to throughput-neutral and the charts cost
  nothing while the signal view is up. Mutate the array in place — the
  registry holds that reference.
- **Every decode view now has its analysis charts**, each the FM pattern
  repeated: FM (6), TETRA (2), SRD (2), ADS-B (4), GSM (4), LTE (5). Three
  things recurred and are worth knowing before porting a sixth:
  - **The chart data is usually computed already, sometimes behind a gate.**
    TETRA's and SRD's and ADS-B's arrays are filled by the decode every block;
    FM's audio spectrum, FM's timing, and **LTE's whole trace** were gated on
    the window's `analysis_mode`, which is always off in `web` mode — the same
    silent hole `fm_spectrum` had. Drop the gate (the cost is small and a
    computation should not answer to who is drawing); do not leave it and
    wonder why the browser chart is empty.
  - **A constellation is two arrays, `publish_binary(a, b)`** — i/x then q/y,
    the spectrum's average/peak layout. Everything else is one array. Carry
    the points projected the way the window draws them (GSM onto the unit
    circle; ADS-B's bit-decision y centred on the expected amplitude), so the
    browser only plots.
  - **The link_health buffer is sized by the stream count.** Twenty-four chart
    streams took it past the old 1280 bytes and the list truncated silently;
    `check-viewer-link` walks every name and caught it. It is 4096 now.
  - **One caveat that is faithful, not a bug:** LTE's PSS-correlation chart
    is empty on a latched capture, because the session skips the full PSS
    search once it has a cell — and the window's PSS chart is empty there too,
    for the same reason. It fills during acquisition. Match the window's data
    source and the browser inherits the window's honesty.
- **A decode view is not a tab.** `view <name>` for one is a `set_decode()`
  *then* a `set_tab()`, in that order — switching the tab first enters
  whichever decode kind is already recorded and leaves it again on the way
  past, retuning twice. Add the name to `viewer_screens[]` in
  `viewer_command.c` and to `enum viewer_screen`.
- `receiver_state` carries one **`screen` name**, which is the view's own
  `id`; `viewForState()` matches on it. It used to carry `tab` and `decode`
  as integers, which is what drew the survey's marks swapped
  (`layer-boundaries/03`).
- **`check-viewer-link` keeps its own list of stream names, twice**, and it
  is not duplication — it is the second statement that makes the first a
  check. Adding a stream means adding the name in three places; the suite
  fails by name until you do, which is how GSM's was caught.

`link_health` names **every** stream, walked from `stream_names[]`, and the
footer shows whichever the page is subscribed to plus any that has dropped.

**Do not read a fresh stream's counts off a screenshot.** `link_health`
arrives about once a second and the counts are per connection, so a tab
selected two seconds before the capture shows the new stream at `0/0` while
its data is plainly rendering above. That looked exactly like a broken
publisher for a while; the server's own disconnect tally (115 sent) against
the client's received count (119) is what settled it.

## Waterfall markers, and who owns a selection

**The marker overlay is one pattern, and it is HTML over the canvas, never
drawn into it.** A `position:relative` waterfall wrap holds the canvas and an
absolutely-positioned `#<view>-markers` div at `top:0`; each mark is a pill
positioned by `left:<pct>%` against the span the last `receiver_state` gave
(`lastLowerHz`/`lastUpperHz`). Drawing into the canvas is wrong because the
waterfall scrolls and would erase the marks. **Every decode view does this
now.** Two shapes, by how many marks a view has: a **single labelled pill**
for a one-carrier view (LTE's found cell, TETRA's identity, GSM's inspected
channel -- `marker`/`marker_hz` or the view's own frequency, a bright pill at
the top), and a **column of bare dots** for a many-mark view (SRD's
transmissions, ADS-B's aircraft -- one small square per log entry, label on
hover, aged down). FM is the odd one, a pill per band-II station across the
span. The rule for which: a label on forty overlapping marks is unreadable,
so a view whose marks pile up on one frequency draws dots; a view with one
mark labels it. The mark's **frequency is a decision that belongs in the view
model**, not re-derived in JS: LTE's window drew it at
`applied.frequency_hz + cell.frequency_offset_hz`, so the model carries
`marker_hz` and the window reads it too -- one frequency, two readers. Clear
the overlay while the charts are up (the mark belongs to the waterfall) and
re-place it from `renderAxis` so a span change moves it without waiting for
the next state.

**A marker's y is its age, and that is half the point.** The window places a
mark at `age_seconds / visible_seconds` down the waterfall so it scrolls with
the signal; a web view that pins every mark at `top:0` piles same-frequency
transmissions on top of each other, so they neither move nor can be clicked
apart (both SRD bugs, one cause -- FM and LTE have one mark each and dodged
it). SRD carries `now_seconds` on its state -- the session's relative clock,
the one `entry.at` is stamped on, because `timestamp_ms` is a wall stamp on a
different origin and cannot do the subtraction -- and the view advances it
locally (`now_seconds` + elapsed) so the marks scroll smoothly between
states. `visible_seconds` is `canvas.height * SAMPLE_BLOCK_PAIRS /
sample_rate` (one waterfall row is one block), and `fitCanvas` uses CSS-pixel
backing stores, so `canvas.height` equals the measured CSS height and the
age-to-pixel map needs no dpr term. **Split the build from the move**: rebuild
the pill DOM only on a content or selection change (the click-survival gate),
and reposition the existing pills (`style.top`) every waterfall row --
touching the DOM every row would destroy a pill mid-click. Marks far apart in
time separate cleanly; the window's pill-collision resolver for ones close in
time is not ported.

**A selection travels as a command only when it changes receiver state.**
GSM's `select arfcn`, LTE's `select cell` and the survey's `select candidate`
retune or re-inspect the receiver, which is shared state, so they go to the
server (`viewer_command.h`'s `select`). SRD's, ADS-B's and TETRA's selections
are *reader's cursors* -- the window's `selected_log` only highlights a mark
and a row, touching nothing on the air -- so they stay in the browser: a
`selectLog(i)` that flips a local index and re-renders. Do not send a command
for a cursor, and do not keep receiver state in the browser; which side a
selection lives on is decided by whether anyone else can observe it. (GSM is
the one whose log-like click *is* a retune -- `select arfcn` inspects a
channel -- so it alone of the decode views goes to the server.)

**`scan` names a technology, `scan stop` does not.** `scan fm` and `scan lte`
each start that band's walk; the Stop button sends a bare `scan stop`, which
the session stops *both* walks on, because a view's Stop button should not
have to know which scan is running. A scan refused (no receiver, no band) is
reported the way the window reports it.

**`renderRows(tbody, rows, rowStyle)` takes an optional per-row style.** Pass
a `(i) => '<style>'` to highlight the selected row (SRD's frame log), rather
than each view re-implementing the `<tr>` map. The click handler is still one
delegated `onclick` on the tbody, gated by a content+selection signature so
the row survives the click (the FM Band II race, one table over).

## How a view divides its height

**The charts are what a reader is here for.** The page's chrome is 12px and
the information tables 11px, and that was measured rather than chosen:
before it, **224 of 900 pixels** went to the title, the tab bar, the hud and
the health footer, and GSM's waterfall came out at 195 of a 676-pixel panel
-- 29%.

A view's own split is then weights on the flex children, and the chart takes
more than half:

| view | the split | main block at 1400x900 |
|---|---|---|
| scope | spectrum and waterfall, even | 342 each |
| survey | chart `2`, candidate table `1` | chart 463 |
| fm | waterfall, then the three panels | waterfall 481 |
| gsm | waterfall `3`, channel scan `1` | waterfall 372 |
| adsb | waterfall `2`, message log `3` | **log** 370 |
| tetra | waterfall `3`, identity log `1` | waterfall 484 |
| srd | waterfall `2`, frame log `2` | even |

TETRA's log is one row per *identity*, not per burst -- a base station has
one -- so it is the chart that needs the room there, the opposite of ADS-B.
Look at what the view's table actually fills before choosing a weight.

**Not every view is chart-led, and assuming they all were was wrong.**
ADS-B is a decoded-message log with a waterfall for context -- the window
gives its table the same prominence -- so the gate asserts the *main content
block*, chart or scrolling list, whichever the view is about. The chart
alone only has to not be a sliver. That rule was written chart-only and
failed on the first log-led view, which is how it got corrected.

Two of those were even splits and should not have been: the survey's table
is **empty** on a capture and scrolls when it is not, and GSM's channel scan
says only "needs a live receiver" unless a receiver is attached. A panel
that is usually blank is not owed half the screen.

**Both floors are gated**, and measured across four viewports rather than
picked: the panel is at least 65% of the viewport, and the biggest chart at
least 25% of the panel -- rising to 40% wherever the panel is 500px or more,
which is where there is actually room to divide. The
gate runs 1400x900 *and* 1024x600: weights divide only what the fixed rows
leave, so on a short page a waterfall came out at 20% of its panel. Each
decode waterfall therefore has a `min-height` of 34% of the panel as well as
its weight (GSM up to 45%, since its two panels scroll), and a form is
`flex:0 1 auto; overflow:auto` so its last controls stay reachable.

**Feed `receiver_state` to a waterfall through `chart.onReceiver(state)` and
caption it with `chart.setCaption(el, text)`.** Together they put it on the
program's own colour range, say which, and keep a reader's `+`/`-`; a view
that calls `onTuning()` itself gets a private range and no caption, and the
gate fails it.

**65% and not 70 for the first floor**, because the health footer is one
line or two depending on whether any stream has dropped yet, and at 1024x600
that is the difference between 420 and 418 pixels. A threshold a dropped
message can cross is measuring the footer.

## Traps that have actually bitten

Each of these cost real time in this repository.

- **An author `display` beats the `hidden` attribute's UA rule.** A
  `display:flex` rule on `#panels > div` laid out *every* view's panel at
  once — three stacked, 1720 px of content in a 757 px viewport. The same
  fault one level down had a hidden chart wrapper eating 136 px. If an
  element carries an inline `display`, toggle `style.display` alongside
  `hidden`, not instead of it.
- **`min-height:0` is what lets a flex child be smaller than its content.**
  Without it a canvas or a long table pushes the column past the viewport
  and the scrollbar returns.
- **A canvas's backing store must equal its laid-out box.** Use `measure()`
  then `fitCanvas()`. Computing a size from the viewport instead is a second
  opinion about a layout CSS already settled, and the two disagree by a
  scrollbar's width.
- **Resizing a canvas clears it.** A waterfall's canvas is its picture, so
  keep rows (`lib/waterfall.js`) and redraw only when `fitCanvas()` reports
  the geometry changed. Do **not** redraw the whole history per arriving
  row: that was measured at 95%+ of this page's JS busy time.
- **Colours belong to the window.** Take them from the view's own `Color`
  constants in `src/gui/view_*.c` — `panel_edge`, `panel_caption`, `row_label`,
  `row_value`, `row_good`, `row_weak` — as the hex of the exact RGB. A panel
  that is nearly the window's colour is one a reader looks at twice.
- **The subscribe parser and the screen names are tables.** Ticket 07 found
  the hand-written version two names short: a client subscribed to
  `survey_spectrum` received nothing, silently, with no refusal.
- **A wrapper needs `flex:1 1 0` as much as the canvas inside it does.**
  The zero basis was put on the canvases and left `auto` on the divs around
  them, which is the same feedback one level up and converges only where
  there is slack. Every chart wrapper is `1 1 0` now.
- **`ResizeObserver` on the container misses a change inside it.** An axis
  label wrapping to two lines at a narrower viewport moves a chart's box
  without moving `#panels`', so the observer never fires. Observe the
  canvases too -- safe, because with a zero basis a backing store does not
  feed its own layout.
- **A panel whose *row count* changes makes every chart above it jump.**
  FM's Station panel pushed a row only `if (s.pty_valid)` and another
  `if (s.rt_valid)`, and on a marginal signal those come and go block to
  block: the waterfall's box oscillated between 465 and 477 pixels every
  couple of seconds. Render the same rows always, with `--` where a field
  has not arrived -- values change, rows do not. The same applies to a line
  of text whose length changes: FM's funnel sentence is one of five of very
  different lengths, so a long one wrapped and moved everything above it.
  Reserve its height (`min-height`), do not let it grow.
- **A view that yields nothing overflows.** GSM's first layout gave the
  channel-power canvas a fixed `flex:0 0 120px` beside a waterfall and two
  readout lines, and the panel scrolled by 121px at 1400x900. Both charts
  are `flex:1 1 0` now, the waterfall weighted `3`. Anything that cannot
  shrink has to be small enough that everything else can.
  **And check the weight landed**: the edit that was supposed to set it the
  first time silently did not -- its replace target had a trailing space --
  so a commit claimed a weighting the page did not have and the waterfall
  stayed small for another day. Read the markup back, or measure the box.
- **Never index a table by an enum's integer.** The survey's mark crossed the
  wire as `enum sdrgui_peak_mark`'s ordinal and `views/survey.js` re-declared
  the order wrong, so the browser drew receiver-like and empty candidates
  swapped -- the pair `CLAUDE.md` says a reader acts on -- and every check
  stayed green, because nothing checks how the browser reads a number
  (`web-visualization/15`). Send enums **by name**, and key the browser's
  tables by name. **Every enum on the wire does now** -- `shape`, `mark`,
  `seen`, `reading_tone`, and GSM's `sch` and `bcch` -- and `tab`/`decode`
  do not travel at all, having been replaced by one `screen` name. There is
  no remaining example of the bad shape to copy, which is why it is written
  down here instead.

## Verifying: which tool answers which question

Three, and they are not interchangeable.

**`make check-web-layout`** — a real browser over the DevTools protocol.
The only thing that can answer *does this page scroll, do these panels line
up, did the text render*. Scrolling and stacking are properties of a layout
engine.

```sh
make check-web-layout                                   # the gate's one size
make check-web-layout WEB_SIZES=1920x1080,1280x720,1024x600
node scripts/web_layout.mjs --png /tmp/page.png         # and a PNG to look at
node scripts/web_layout.mjs --tab gsm --file testfiles/gsm_arfcn_69.bin \
    --rate 2000000 --extra "--arfcn 69" --png /tmp/gsm.png
node scripts/web_layout.mjs --tab fm --click fm-charts \
    --file testfiles/fm_rds_tsf.bin --rate 2048000 --freq 89.5M --png /tmp/c.png
```

**`--click <id>`** clicks one element after showing the tab and before the
PNG — a view's own control a tab click cannot reach, such as FM's `fm-charts`
("Show charts") toggle. It is how you screenshot a mode the tab does not open
into; without it the gate only ever sees a view's default arrangement.

A PNG from it is worth trusting *because the same run already asserted the
text is there* — ticket 07's headless screenshot showed the canvas and left
every value blank, which is worse than no picture.

**A Node DOM shim against a live server** — the real page's bytes in a fake
DOM, driven by a real WebSocket. Answers *what did the page decide*: the
generation rule, the reconnect, the subscribe line sent on a tab switch.
Fast, no browser. **Structurally blind to layout.** Still a scratch harness;
ticket 11's (a) is to commit it.

**Not every view shows a measurement, and `check-web-layout` assumes they
all do unless told.** It asserts "has a canvas", "its biggest chart is not a
sliver" and "its main content dominates the panel". A **form** — Settings,
Calibration — has no canvas and a panel sized to its content, because a page
of controls stretched to fill 900 px is worse than one that stops. Those
three are skipped for a form by name, and the scroll assertions carry it
instead, which is what "all its controls are reachable" means for one. That
assumption has now been wrong twice: ADS-B's table, and a form.

**Drive a view over a capture that is not its own technology.** Every
refusal path — "wrong sample rate", "outside the allocation", "nothing to
read until a cell is found" — is only reachable that way, and those are the
panels a reader most needs to be right: an empty table and a sentence saying
why are different answers. `node scripts/web_layout.mjs --file X --rate R
--freq F --tab <view> --png OUT` does it; note the flags are `--rate` and
`--freq`, not `--sample-rate` and `--frequency`, and passing the wrong
spelling silently gives you the FM defaults and a picture that proves
nothing. It also *found two layout faults in the FM view* (ticket 07's SRD
comment) that looking at FM over an FM capture could not.

**The window, for comparison.** `make screens NAMES="<view>"` renders the
raylib screen the web view mirrors. Three cautions, the third measured on
GSM: a comparison across a build is a comparison at two machine *loads*
unless both sides are rendered warm — a cold run right after a full compile
processes fewer blocks and reads as a regression. A waterfall makes the PNG
non-reproducible byte-for-byte. And **check that before concluding
anything**: two renders from the *same* binary differ on any screen with a
waterfall, so a byte comparison there proves nothing in either direction.
What does settle it is `git status` — if no file under `src/gui/` changed,
the window's screen cannot have — plus reading the PNG and checking the
values.

**Drive it over the right capture.** `scripts/web_layout.mjs` takes
`--file`, `--rate`, `--freq` and `--extra` ("--arfcn 69"); played at the
wrong rate a capture decodes nothing and the page shows a correct layout
full of "awaiting", which is a picture that proves the layout and nothing
else. Its server duration allows for the FM tab's 30-second wait for the
station name — over a capture that is not the FM one, that wait is spent in
full every run, and a budget that ignored it had the server exiting before
the last tab was reached.

Whatever you build, drive it against a real server over a capture:

```sh
./sdrprobe web --no-browser --file testfiles/fm_rds_tsf.bin --sample-rate 2048000 \
    --frequency 89.5M --serve-port 8790 --duration 60
python3 scripts/viewer_client.py --port 8790 --subscribe fm_state \
    --send 'view fm' --count 40
```

**When a harness assertion fails after you changed markup, suspect the
assertion first.** Three did in one session — they matched a bare
`<td>N</td>` that had gained a style, drove `resize()` through a viewport it
no longer reads, and counted a CSS property across every view's markup. All
three were stale claims, not regressions. The `check-claims` skill is the
long form.

## No npm, no framework, no CDN — and no automation stack either

Ticket 01's constraint, restated by 13 and 14 and reaffirmed against
SolidJS. It extends to the tooling: `scripts/web_layout.mjs` speaks CDP with
Node's own `fetch` and `WebSocket` in about sixty lines rather than pulling
in Playwright and a second managed browser. A test harness that breaks the
constraint is the constraint held everywhere except where it is checked.

## Keeping this file true

**Update it when a view lands, and say what changed.** A skill is
instructions that will be followed without being re-read, so a silent edit
changes how this repository is worked on. After each of the remaining views:

- Did a rule here turn out to be wrong, or to need a caveat? Correct it —
  a wrong claim in a skill is worse than a missing one, because it is
  trusted.
- Did something cost time that this file does not mention? Add it, with the
  evidence attached rather than as advice.
- Did the "three files, and a fourth is a signal" prediction hold? If a view
  touched more, either the prediction or the architecture is wrong, and
  ticket 14 wants to know which. **Across all seven it held for the page
  side and never for the whole change**: a view is three `web/` files *plus*
  a model header, a builder, a check, a Makefile rule, a stream, a screen
  name and a `viewer_session.c` call. That is nine or ten files, and the
  prediction was only ever about `web/`. Say "three page files" rather than
  "three files".
- Name the change in your reply: which section, what moved, and what in the
  session was the evidence.
