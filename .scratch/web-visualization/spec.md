# Web visualization

Explore a browser visualization for sdrprobe without weakening the native
receiver, DSP and testability boundaries. The first decision is where the
network boundary belongs: after acquisition as raw I/Q, after DSP as derived
display state, or around an Emscripten build of most of the application.

**Decided 2026-09-16.** The boundary is after DSP: the native process keeps
acquisition, receiver control, DSP and persistence, and serves a **Viewer
link** on loopback carrying **State updates** out and **Viewer commands** in.
The seam both frontends share is a **view model** -- plain data saying what a
screen shows -- so the raylib window and a browser Viewer are alternative
readers of one object rather than two presentations kept in step. They are not
run at the same time. ADR-0027 and its amendment carry the reasoning;
`issues/01-*` carries the decisions and the two claims of its own that were
measured wrong.

## Constraints

- Preserve ADR-0002's freshness rule: a slow visualizer drops obsolete frames
  rather than accumulating latency.
- Keep receiver control transactional and owned by the native runtime unless
  a browser-specific backend proves otherwise.
- Send domain measurements and events, not raylib draw calls or `struct app`.
- Keep control outcomes reliable and ordered; visualization frames may be
  replaceable.
- Do not make WebUSB-only browser support the primary product path.
- Do not introduce a uniform technology interface solely for serialization.

## Settled

- **Remote access**: loopback only. The bind address is the authorization
  boundary, which is what lets a Viewer command carry no credential.
- **Capture files in the browser**: not on this path, and not declined --
  capture analysis in WebAssembly needs no receiver, no stream and no server,
  shares no code with the Viewer link, and remains its own decision.
- **The raylib presentation**: kept and primary, migrating onto the shared
  view model view by view. Retiring it is a further amendment to ADR-0027 and
  would owe an accounting of `check-layout`, the `*_layout.h` headers,
  `panel_rows.h` and `make screens`, none of which have web equivalents.
- **WebUSB**: no. Chromium-only, and a new backend rather than a recompile.

## Still open

- Subscription-driven computation. Ticket 09 makes the Viewer link's aggregate
  demand reach frame advancement; today subscriptions suppress sends only,
  after the Scope work has already run.
- **The input half of the seam, narrowed but not closed.** Switching the
  top-level tab now has an answer -- `view scope`/`view survey`
  (ticket 07, 2026-09-17), through the same `set_tab()` a click already
  used, no click reproduced. What remains is everything inside a screen: a
  candidate clicked in the survey chart, a log row selected, a drag-zoom --
  161 raylib input call sites in all, hit-testing done inline against
  rectangles that exist only while drawing.
- Whether more than one Viewer may send commands at once.
- **Nobody can look at the browser page.** `make screens` is raylib-shaped to
  its foundations -- `--screenshot` dumps this process's last frame -- so the
  one surface this project added has no equivalent of the rule every other
  drawing here is held to. Ticket 11, which depends on ticket 13.
- **The page is a C string literal**, 307 hand-escaped lines of HTML, CSS and
  JavaScript in `src/viewer_page.h`. Nobody can comfortably edit it and no
  check can read it without extracting it first. Ticket 13.
- **The page is also one file mixing the three concerns ADR-0007 split apart**
  on the native side -- generic formatting, bespoke SDR drawing, and the
  application's own socket and state -- with six more views scheduled to land
  in it. Ticket 14 applies that ADR's decision to the frontend that did not
  exist when it was made; ticket 13 is its first phase.

## Tickets

1. `issues/01-stream-derived-state-to-a-web-client.md`
2. `issues/02-one-advance-step-the-window-and-headless-both-drive.md`
3. `issues/03-the-scope-view-model-and-its-first-reader.md`
4. `issues/04-a-websocket-server-with-nothing-wired-to-it.md`
5. `issues/05-the-viewer-link-and-the-first-state-updates.md`
6. `issues/06-viewer-commands.md`
7. `issues/07-migrating-the-remaining-views.md`
8. `issues/08-viewer-link-health.md`
9. `issues/09-subscriptions-drive-scope-computation.md`
10. `issues/10-a-metadata-subscriber-spins-the-serve-loop.md`
11. `issues/11-looking-at-the-browser-page.md`
12. `issues/12-three-faults-with-no-check-behind-them.md`
13. `issues/13-the-page-as-files-rather-than-a-c-string.md`
14. `issues/14-restructuring-the-web-view.md`
15. `issues/15-survey-marks-swapped-in-the-browser.md`
16. `issues/16-the-window-reads-the-model-too.md`
17. `issues/17-the-two-overlays-as-state-and-commands.md`
18. `issues/18-a-calibration-applied-in-the-browser-is-never-saved.md`
19. `issues/19-survey-to-decoder-from-the-browser.md`
20. `issues/20-tuning-controls-on-the-decode-views.md`
21. `issues/21-scan-controls-gsm-and-the-lte-band.md`
22. `issues/22-choosing-the-calibration-reference.md`
23. `issues/23-recording-from-the-browser.md`
24. `issues/24-the-signal-report-reads-every-capture-as-8-bit.md`
25. `issues/25-save-signal-and-signal-report-on-a-waterfall.md`
26. `issues/26-scope-magnitude-and-scatter-views.md`
27. `issues/27-gsm-decode-options-and-adsb-hold.md`
28. `issues/28-site-and-antenna-pick-lists.md`
29. `issues/29-help-in-the-browser.md`
30. `issues/30-prototype-fm-audio-in-the-browser.md`
31. `issues/31-fm-audio-in-the-browser.md`
32. `issues/32-changing-site-leaves-the-installation-behind.md`
33. `issues/33-applying-during-a-drift-re-check-strands-the-receiver.md`
34. `issues/34-the-b210-ignores-a-ppm-correction.md`
35. `issues/35-the-startup-form-forgets-a-site-with-no-lock.md`
36. `issues/36-a-sweep-under-way-is-filed-under-the-new-setup.md`
37. `issues/37-an-unclaimed-ppm-can-reach-the-file.md`
38. `issues/38-a-saved-signal-loses-its-sidecar.md`

## Parity with the window

**Decided 2026-12-26: every capability of the window gets a route in the
browser, though it may look different.** Tickets 18 to 31 are that list, from
comparing the two in source. The window stays the primary presentation
(ADR-0027).

Declined, so nobody reopens them by accident:

- **The startup form** -- it runs before a session exists (ticket 17).
  `--receiver-label` and its environment variable stay the way to set that.
- **One-click calibration apply** -- staging and applying stay separate acts
  (ticket 18 makes the second one save).
- **Downloading a capture** -- recordings stay on the receiver's machine.

Two more were on this list while the window had them: letter and number
shortcuts, and claiming a legacy correction. The window went in 0.70.0 and
tickets 42 and 48 put both in the browser in 0.71.0.
