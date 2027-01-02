# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

`AGENTS.md` carries the exhaustive per-file and per-view tour (every CLI flag, key,
button, and file). This file covers the build/test loop, the big-picture
architecture, and the invariants that are easy to break. Read `AGENTS.md` when you
need the detail.

## Build & test

```sh
make                  # every target and what it is for; the default goal
make sdrprobe         # build the program (needs librtlsdr, pkg-config, Python 3)
make check            # everything below, ~130 s warm, no receiver
make check-touched    # only the suites covering what git says changed
make check-dsp        # the four DSP checks below
make check-sdr-dsp    # one check in isolation — generic core
make check-gsm-dsp    # GSM module (+ the core it reuses)
make check-adsb-dsp   # Mode S / ADS-B module
make check-band-plan  # the frequency allocation table
make check-options    # the command line: every flag, value, and rejection
make check-freq-window # every chart's zoom, pan and clamp arithmetic (node)
make check-page-data  # waterfall rows through a retune, and a kept log (node)
make check-page-contract # every field a view reads is sent, and the reverse (node)
make check-survey-sweep # the sweep's step plan, fold, and measurement
make check-survey-session # the survey's machine: sweep, ask again, watch, measure
make check-startup-session # find a reference, measure the crystal, hold it at the gate
make check-block-loop # the loop under every scripted run
make check-scripted-runs # what a scripted run says and exits with, and which scans are busy
make check-startup-runtime # what a tuning Auto's receiver refuses leads to
make check-page-calibration # the Calibration tab's Start and Scan GSM, block by block
make check-suspect    # candidates that look like the receiver, not the band
make check-reading-origin # whose oscillator a reading belongs to
make check-clock-chain # a clock family in octaves, not harmonics
make check-lte-chain-analysis # one LTE chain walk, over both LTE captures
make check-calibration # the lock gate, and the machine that fills its buffer
make check-settings-apply # what is measured is saved and what is typed is not
make check-gps-calibration # calibrating on the GPS's pulse, and losing it
make check-gps-view   # the GPS tab: its sentences, the clocks, a day of readings
make check-scan       # the band scan's coverage and the channel it chooses
make check-adsb-analysis # trace latching, the message log, the funnel
make check-gsm-continuity # whether consecutive SCH decodes hang together
make check-gsm-bcch   # four bursts to a System Information message
make check-nr-dsp     # 5G cells from samples: the sequences and the search
make check-nr-mib     # 5G's Master Information Block, coded and read
make check-nr-control # 5G's polar code, and how SIB1's control is laid out
make check-nr-shared  # 5G's shared channel: its code, and where SIB1 is in it
make check-nr-sib1    # 5G's SIB1 and where it is, planted and on air
make check-nr-sib1-message # whose cell 5G's SIB1 says it is
make check-nr-scan    # the 5G raster, its tunings, which cells stay, and whose
make check-nr-scan-session # the 5G scan's passes, one look after another
make check-nr-whose   # whose the cells of one 5G look are
make check-nr-view    # the 5G scan step by step, and where it leaves the receiver
make check-wifi-ofdm  # an 802.11a/g frame from samples, each rate and its level
make check-wifi-dsss  # an 802.11b frame from samples, each rate and its level
make check-wifi-frame # what a WiFi frame says, and how far its lengths are trusted
make check-wifi-stream # WiFi frames from a stream cut anywhere, and a gap in it
make check-wifi-session # WiFi networks, devices and the last frames, as they are heard
make check-wifi-listen # WiFi's samples from the ring, each once, and the time passed by
make check-wifi-scan-session # the walk along the WiFi channels
make check-wifi-pcap  # WiFi frames as pcap records, and what stays out
make check-wifi-view-model # the WiFi screen's networks, devices, log and words
make check-wifi-view  # the WiFi view: where the receiver goes, and the file
make check-lte-transport # CRC-24A, the fillers, and the circular buffer
make check-lte-control # the LTE control region, laid out and read
make check-lte-remove # an LTE cell taken out, and the one under it
make check-lte-sib1   # a subframe 5 to a transport block, every arrangement
make check-lte-sib1-message # whose cell SIB1 says it is
make check-lte-si-message # what a cell says about 5G, and the blocks it lists
make check-lte-sib1-session # when to widen for SIB1, when to stop, whose it is
make check-lte-sib1-borrow # the borrowed rate always goes back
make check-lte-scan-session # a band scan's passes, one after another
make check-lte-whose  # a band scan moving the receiver, and what it borrows
make check-tetra-dsp  # a TETRA carrier to dibits
make check-srd-dsp    # SRD 430-440 MHz OOK/Manchester DSP
make check-srd-frame  # SRD 430-440 MHz frame extraction
make check-tetra-sync # descramble, depuncture, Viterbi, and the parity
make check-acquisition # the block slot, both its modes, and its shutdown
make check-sample-format # the same signal in an 8- and a 16-bit container
make check-device-profile # what a receiver is, in the terms the numbers need
make check-capture-sidecar # what a capture says about its own bytes
make check-probe-capture # the probes read the container a capture has
make check-probe-sources # every C file in scripts/ still compiles
make check-touched-picks # a changed file picks the suites that cover it
make check-device-backend # the contract a receiver has to satisfy
make check-soapy-backend # the B210's backend, and a board that is pulled out
make check-installation # what a measurement belongs to
make check-survey-installation # a change of site takes the installation with it
make check-survey-handoff # the survey's controls, and where a candidate goes next
make check-fm-scan-session # the FM scan, pass by pass: sweep, visit, name
make check-decode-controls # the decode views' controls as a browser asks for them
make check-signal-pick # a signal picked off a waterfall, saved and reported on
make check-calibration-reference # choosing what to calibrate against, and what it leaves behind
make check-loop-watch # whether the serve loop keeps up, and what is slow
make check-add-argument # the refactoring tool below, against its own traps
make check-make-help  # every target is listed, and says what it is
make check-gsm-session  # a GSM decode, block by block
make check-tetra-session # a TETRA decode, block by block
make check-lte-session  # an LTE decode, and the repeat a message needs
make check-adsb-session # Mode S, and the even/odd pairing across blocks
make check-fm-session   # an RDS decode, and the bits it must not recount
make check-json-writer # JSON into a buffer of fixed size, and its end
make check-viewer-message # what each Viewer stream says, and when it is silent
make check-web-layout # the page in a real browser, at several sizes
make check-no-graphics # the shipped binary links no graphics library
make check-pipelines  # the built program over testfiles/, asserting on stdout
make hooks            # run `make check` on every git push (once, per clone)
make clean
```

**That list is what a bare `make` prints, and it is generated rather than
written down.** The default goal is `help`. A list of a
hundred targets kept by hand is a caption that stops agreeing with the picture
above it, so `scripts/make_help.py` reads the `#:` line above each rule --
and for a `check-*` rule with no `#:` line it reads that suite's **own**
`check_report("what it covers")` sentence, the same line the suite prints
when it runs. A target added with neither is listed as undocumented and
`check-make-help` fails, for the same reason the `NOT GATED` and `MISSING`
audits further down exist: the failure is invisible from a green run.

**Run the suite that covers the change, not all of them.** Most suites are
under a second and the full set is **about two and a half minutes**, so `make check`
after every edit turns a fast loop into a slow one.

**There is one binary, and the browser is where it is looked at.**

```sh
./sdrprobe [web] [flags]      # serves the browser Viewer, opens a browser at it
./sdrprobe headless [flags]   # no browser: prints to stdout
```

A bare run is `web`, on loopback. There was a desktop window until 0.70.0
(ADR-0029), and `v0.69.0` is the last tag with it. Nine flags went with it and
are refused **by name**, because a flag that quietly did nothing would leave a
script believing it had worked.

**No graphics library is linked, and `check-no-graphics` asks the shipped
binary rather than a contrivance.** It runs beside an antenna on a box with no
graphics stack; the drawing happens wherever the browser is.

**The rule for where a function goes** is ADR-0012's: what *decides* does not
live beside what draws. A decision goes in a session, an area's `*_runtime.c`
or a view model, and `web/` draws what it was sent. "The window" in `web/`'s
comments, and in the history below, is that desktop window.

**~130 s warm, measured once 2026-12-27 on 91 suites and 15 199 checks.**
`check-signal-probe` was the pole at about 35 s and is under 3 now that the
carrier search's coarse grid is one transform (`signal_coarse_lines()`), so
what is said below about it as the pole is history. Before that, removing
the window took seven suites and 12 000 checks of its geometry, and about a
third off the time.

**A gate time written down is a caption that stops agreeing with its
picture.** Re-measure before quoting it, with `time make check` on a warm
tree; the `#:` line above each rule is generated for exactly this reason and
this paragraph is not.

**Two of the four reductions below no longer reproduce, re-measured on the 83-suite gate**,
and neither is worth acting on:

- **`CHECK_JOBS` past 4 makes no measurable difference.** Two passes, one in
  each direction: -j4 read 148.1 and 150.6, -j8 read 136.5 and 145.7. The
  6% gap between them is smaller than the 15% spread *within* -j6 (136.7 and
  158.9). Only -j2 is clearly worse. `nproc/2` stays, not because it wins but
  because nothing beats it by more than the noise.
- **Ordering `CHECK_UNITS` longest-first no longer helps.** It had decayed --
  `check-lte-chain-analysis`, the third-longest suite at 13.6 s, had been
  appended at position 80 of 83 -- so it looked like an easy win. Sorted by
  measured time the gate read 158, 165 and 207 s against a 148-151 s
  baseline: no better, and possibly worse. The pole (`check-signal-probe`) is
  already first, and with 83 jobs in 4 lanes `make -j` fills the tail by
  itself.

**Where the time went, measured 2026-09-27 against a 220 s gate that still had
the window:**

| suite | wall | of which running |
|---|---|---|
| `check-pipelines` | 66.2 s | the built program over every capture |
| `check-signal-probe` | 61.3 s | **58.1 s** |
| `check-web-layout` | 36.4 s | a real browser over the DevTools protocol |

Three poles now, not two: `check-web-layout` was not in this list at all and
is the third largest. `check-signal-probe` has gone from 39 s of running to
**58**, which is the one worth understanding before anything is split --
the suite got slower, and nobody measured why at the time.

**That measurement also settles `.scratch/gate-time/` ticket 02 again, and
more firmly.** It is **wontfix** because the cost is *execution*, not
compilation: `check-signal-probe` is 58.1 s of running against 3.2 s of
compiling, so caching the compilation nothing caches would buy three seconds
of sixty-one. The earlier wontfix rested on four seconds of fifty-seven and
the same conclusion survives the gate tripling.

Splitting the pole is still the precondition for anything else, and the
arithmetic is worth doing first: at `-j4` the floor is the *longest single
suite*, so splitting `check-signal-probe` into four makes `check-pipelines`
at 66 s the new floor and buys packing rather than the whole 58 s. Expect
20-30 s, not 58. 40 of the 88 suites are under a second each.

**What took it from 242 s to 57 on the gate of the day.** Four things, each
measured, none of them a guess:

1. **The units run in parallel** -- `-j$(CHECK_JOBS)` with
   `--output-sync=target`, which buffers each suite's output so the report
   still reads as a report. 242 to 171.
2. **`signal_find_carrier()` was fixed**, which is where 54 s of one suite
   went. Its coarse grid was four times the main lobe it probed with and had
   blind frequencies; correcting it made the scan both right and 3.5 times
   faster. 171 to 115. See `SIGNAL_COARSE_PAIRS`.
3. **`CHECK_UNITS` is ordered longest-first.** `make -j` starts targets in
   list order, so a long suite late in the list adds its tail to the end of
   the run instead of overlapping it. 115 to 95.
4. **`check-pipelines` is one more job in the pool**, started first, rather
   than a serial phase after the units. 95 to 72, and the work since has
   taken it to 57.

**`CHECK_JOBS` is half the cores, not all of them, and that is measured** --
these suites stream large float arrays and saturate memory bandwidth before
they run out of cores, so on this eight-core machine the units phase read
-j2 88 s, -j3 71, **-j4 66**, -j5 68, -j8 72, -j16 78. Past four, another job
makes every running job slower.

**What is left is a floor, not waste, and that is also measured.** The units
phase is 49 s and `check-signal-probe` alone is **45** -- so the other 57
suites and all ~200 translation units fit in four seconds of slack behind it.
`check-pipelines` is 35 s and entirely overlapped. Which is why
`.scratch/gate-time/` ticket 02 -- caching the compilation nothing caches --
is **wontfix**: a 58-rule Makefile rewrite to buy four seconds of
fifty-seven. It would be worth its day the moment the pole stops being one
process, and the ticket says what would do that.

**`src/` is six layers, and which one you change is most of what a check
costs.** `core -> tech -> model -> runtime -> server -> app`; a layer
may include only what is beneath it, `check-layers` holds that, and every
include names its layer (ADR-0028). Measured on this machine 2026-12-28,
against a gate of 126 to 140 s:

| changed | suites picked | `check-touched` |
|---|---|---|
| `runtime/frame_advance.c` | 3 | 24 s |
| `model/survey_view_model.h` | 11 | 58 s |
| `tech/gsm_dsp.c` | 9 | 33 s |
| `core/sdr_dsp.c` | 31 | 74 s |

**There is a 24-second floor**, 37 when the first row was measured again on
2027-01-01: any change under `src/` pulls in
`check-pipelines`, which runs the built program over every capture.
Nearly any also pulls in `check-scripted-runs`, which builds the program again
to give it a receiver that fails: about 14 s, beside the other. The
picked suites run `CHECK_JOBS` at a time, as the gate's do; until 2026-12-28
they ran one after another, and a `core/` change cost more than the gate.

The loop is three sizes:
`make check-<one>` while iterating, `make check-touched` before committing --
it picks by each check rule's prerequisites, by what the compiler (`-MM`) says
the suite includes, and by the captures its source names, and prints how many
suites it skipped -- and `make check` as the gate, which `make hooks` makes
git run for you: it points `core.hooksPath` at `scripts/hooks/`, whose
`pre-push` refuses a push whose tree does not pass. `git push --no-verify` is the escape
hatch. Nobody should have to type `make check`; the hook is what remembers it,
and it is the only gate this repository has -- there is no CI behind it.

A picked run is worth what it says and no more: three of twenty-eight suites
green is three suites green. That is enough while working and is not a claim
that a change is sound. One gap is known: a change under `src/` does not pick
`check-web-layout` or `check-no-graphics`, though both run the built program;
the first alone takes over a minute. Captures are not in git, so a changed one
has to be named: `FILES=testfiles/...`.
**ADR-0012
governs what belongs in it: every decision the program makes must be reachable
by a check that needs no receiver and no person — drawing is
exempt, deciding is not.** The rule that keeps that true is that a function
which draws or reads input may not also decide; if it computes a threshold,
chooses a range, maps a pointer to an index, or advances a state machine, that
part comes out into a unit with a name. Logic not yet reachable is listed in
`.scratch/testability/`, one ticket per area — add to it rather than leaving a
gap implicit.

**What happened in a session** — `--debug-log FILE` (or `-` for stderr) records
one line per event: every retune with its outcome, every calibration step, each
view a Viewer opened, what a scan found. Off by default and free when off. It
is the first thing to ask for when somebody reports that a button did nothing:
it says whether the command arrived and what came of it.

**A change that draws is not finished until somebody has looked at it.**
`make screens NAMES="gsm lte"` photographs those tabs of the browser Viewer
over captures -- no receiver, about ten seconds each -- into `build/screens/`,
and the Read tool displays a PNG. Look at the ones your change touched, and at
their neighbours; bare `make screens` takes all twenty and two minutes, which
is the wrong tool for a change that moved one panel.

`src/tech/lte_findings.h` turns those numbers into sentences, in the broadcast
panel and as `lte-chain-finding` lines. One of them is a refusal and it is the point: a Doppler and a residual tuning
error are one phase, so at 1.16 km/h per hertz the drift measures the crystal
with any motion buried inside it, and indoor against outdoor is not measured
at all.

**The delay spread is bounded at both ends and the bounds are not the obvious
one.** An earlier version refused to place it among 36.104's profiles because
EPA (45 ns), EVA (357) and ETU (991) are all finer than the ~1010 ns of one
over the references' 990 kHz span. That was the wrong criterion: 1/span
resolves individual taps, and this estimator measures the *scatter* of the
phase steps, which for a spread tau is 2*pi*90kHz*tau. Its floor is the noise,
`1/sqrt(rho)` of phase error per step -- 559 ns at 10 dB of RS-SINR, 177 at 20,
70 at 28 -- so EVA and ETU are comfortably measurable at the 28 dB the cells
here read and only EPA is out of reach. The real limit is at the top: the
scatter follows sin(phi) rather than phi, so it reads 9% low by three quarters
of a radian (1326 ns) and the steps wrap at one (1768 ns), past which the
number is not a delay. All three cases are named on screen for what they are.

The cell panel is a table of what each measurement *did*, not what it says
this block: smallest, mean and largest since the identity last changed
(`src/tech/lte_stats.h`, and `lte-chain-stat` lines in the headless report). Every
one of those moves -- a correlation drops when somebody walks past the
antenna, a reference power follows the fading -- and one reading cannot tell a
marginal cell from a steady one. **The reset on a change of identity is
load-bearing**: a carrier here alternates between two cells block to block,
and an average across both would sit under a heading naming one of them. It
also caught a fault nothing per-block could show: the chain was picking its
primary cell by reference power, an invented identity's power reads high often
enough to take first place, and the primary flipped often enough to reset a
run of 146 blocks to 3.

**`check-web-layout` is necessary and nowhere near sufficient.** It drives a real
Chromium at several sizes and asks whether anything overlaps, runs off or
scrolls sideways, and whether every control has a help entry. It cannot see a
picker offering bands the receiver cannot tune, a field reading "N/A" under a
caption that promises a number, a message naming the wrong technology, or a
chart that came out blank. Every one of those shipped in this program, and all
were obvious in a picture.

**`make check` passing is not the same as being right.** A round trip cannot
check a convention both directions share, and this repository has lost months
to that twice — a conjugated LTE primary sequence and a scattered GSM SCH field
layout, both green throughout. Before trusting a decode, diagnosing one that is
wrong, or pinning a real-capture answer in a check, the `dsp-validation` skill
in `.claude/skills/` carries what corroborates such an answer and what merely
agrees with it. **Whether a change *improves* anything is a different question
with its own failures** -- measuring where the answer cannot show, comparing
two implementations at different gains, drawing noise once -- and
`does-it-help` carries those, along with how to choose a constant by measuring
where it breaks -- and **a refactor that is supposed to change nothing is the
same question run backwards**: the survey's machine came out of its view with
55 suites green, both capture surveys byte-identical and the screen
byte-identical, while the settle that throws away stale blocks was disabled.
A capture never retunes, so no capture can exercise it. What caught it was one
line the program already prints about itself, `survey blocks 26 settling 13`,
on a live sweep.

**A check that fails on its first run is more often a wrong claim than a found
bug.** These checks carry prose, and prose can be false beside impeccable
arithmetic: six wrong claims were written in one session -- a property
asserted of a superset, a worst case confused with a measurement, two things
asserted not to collide that cannot coexist, an expression subtracting a term
from itself. Read the claim before changing the code; the `check-claims` skill
carries how.

There is no CI and no linter, and the test framework is one header:
`tests/check.h` holds the counters, the comparisons (`check_int`, `check_close`,
`check_size`, `check_str`, `check_true`, and `check_msg(condition, fmt, ...)`
for a message of your own) and `check_report("what it covers")`, which prints
the suite's one-line summary and returns the exit code. A check is still a
`main()` calling `test_*()` functions; to run a *single* test, temporarily
comment out the others — there is no filter flag. `make check` hides the
compiler commands so it reads as a report; `make V=1 check` shows them, which
is what you want when a build fails rather than a check. `check-pipelines` is the exception: a POSIX
`sh` script (`tests/pipelines.sh`) that runs the built binary over the captures
in `testfiles/` and greps its stdout, which is what proves the units are wired
together.

**Threading a new parameter through a function with dozens of call sites** --
which this repository keeps needing, and which was a scratch script three times
before it became a tool:

```sh
make add-argument FILE=src/foo.c FUNC=bar INDEX=1 VALUE='&app->source'
make add-argument FILE=--self-test
```

`scripts/add_argument.py` inserts an argument at a position in every call to a
named function. **It is literal- and comment-aware, and the scratch version was
not** -- asked to insert at index 2 in `f(a, "comma, inside", b)` it produced
`f(a, "comma, NEW, inside", b)` silently, because a comma inside a string sits
at brace depth 0. It survived three real refactors only because every insertion
happened to be at index 0 or 1, ahead of any such string. `check-add-argument`
pins that case and nine others. It is a text tool and rewrites a prototype the
same way it rewrites a call, so read the diff.

White-box diagnostics (not tests — they print a walk through a decode chain and
compile the module's `.c` in to reach its statics):

```sh
make probe-gsm-chain                        # defaults to testfiles/gsm_arfcn_69.bin
make probe-gsm-chain FILE=captures/x.bin
make probe-adsb-chain FILE_ADSB=testfiles/adsb_modes1.bin
make probe-lte-chain FILE_LTE=testfiles/lte_b20_pci28.bin
make probe-periodicity FILE_PERIODICITY=captures/x.bin   # LTE or NR? which grid?
make probe-signal FILE_SIGNAL=captures/x.bin AT_SIGNAL=300000 \
    CONTROLS_SIGNAL=-200000,600000                      # on air, or noise?
make probe-ook FILE_OOK=captures/x.bin       # where are the transmissions,
                                             # and what modulation are they?
make probe-srd FILE_SRD=captures/x.bin       # and what do they say? runs,
                                             # chips, violations, frames
make probe-fm-filter FILE_FM_FILTER=testfiles/fm_rds_tsf.bin  # RDS: which biphase filter?
make probe-two-cell                          # two cells on one carrier: how often?
make probe-fcch FILE_FCCH=captures/x.bin RATE_FCCH=2000000 CARRIER_FCCH=400000
                                             # every coherent tone in a GSM
                                             # channel, and which is the FCCH
```

`probe-periodicity` is the odd one out: it demodulates nothing, and works on a
signal no technology module here understands. Two lag correlations -- a burst folded over
its own period, and the cyclic prefix against itself -- say whether a carrier
is LTE (a burst every 5 ms) or 5G NR (every 20, and none at 5), and whether it
runs at 15 or 30 kHz. It is how band 28 was found to be carrying NR rather than
a weak LTE cell. Both measurements now live in `signal_probe` -- they were
statics in a `main()`, so nothing in the program could call either -- and this
file is the walk and the conclusion over them.

`probe-nbiot` is the gate the `rf-environment` skill demands before a
technology gets a ticket, written for NB-IoT and useful as a shape. It
correlates against the narrowband primary synchronisation signal -- a
length-11 Zadoff-Chu, the same in every cell, repeating every 10 ms -- and
reports the peak against its own floor and how much of it comes back a frame
later. **`FILE_NBIOT=--self-test` lays the sequence into noise and finds it at
12.8 deviations with a 105% repeat**, which is the half that makes a null
worth anything: a negative from a detector nobody has seen fire is not a
finding. Six band 8 carriers read 2.9 to 5.1 deviations and 50 to 79%, against
a known-empty LTE capture at 4.0 and 68%.

`probe-lte-chain` reports what the multi-cell search made of each block
beside what the single-cell one did, because until that line existed
`lte_cell_search_all` had **no route to a capture at all** -- `--lte-chain`
refuses a file, so it was reachable only with a receiver attached, which is
how it came to lose a cell on a committed test capture with nothing noticing.
Its summary says how often it came back silent and how often the single-cell
search refused, and the first may never exceed the second.

`probe-two-cell` is the odd one out in a different way: its subject is a
*check* rather than a capture. It builds the two-cell fixture over forty draws
of its interfering traffic and reports what the multi-cell search makes of
each, which is what turned "this check is flaky under clang" into a number --
and it is compiled from `tests/lte_dsp_test.c` itself, with `-DLTE_TWO_CELL_SWEEP`,
because a harness that copies a fixture is running a second fixture.
`MODE_TWO_CELL=--fixture` hashes the fixture stage by stage, which is how two
compilers can be asked where they stop agreeing.

`probe-signal` is what `signal_probe` says about a capture **at a signal and
at its controls**, and the shape is the point: a measurement at one frequency
is a number, and the same measurement where nothing should be is what makes it
evidence. An AIS null was worth nothing until the same code put a known TETRA
carrier 16 dB clear of its own controls. It exists because one session wrote
six variants of it -- for the symbol-rate line, the bursts, the envelope, the
spectral shape, the AIS channels and the ILS sidebands -- and threw every one
away with the answer left in a transcript.

`PAIRS_SIGNAL` limits how much of the capture is used, and **it used to change
the answer**: `carrier_power_fraction` mixes at one fixed frequency, so a
drifting carrier walked out of phase over a long look and the mean cancelled
against itself -- which reads exactly like modulation, because modulation is
what the statistic is looking for. The 75.0005 MHz harmonic read 0.888 to
0.921 from 0.07 s to 1 s and **0.779 at 2 s**, crossing
`SIGNAL_BARE_FRACTION` and turning a bare carrier into a modulated one.

It is a mean over **segments** of `SIGNAL_STANDING_SEGMENT_BLOCKS` now, and
the same capture reads 0.905 at one block and 0.923 at 2 s. The segment length
is measured from both ends -- one block reads exactly 1.0 whatever it holds,
so B blocks of noise read about 1/B, while a long segment cancels -- and 64
has the most drift margin of the lengths tried while keeping noise an order of
magnitude under the threshold: a bare carrier stays over 0.98 out to 10 Hz/s,
0.13 ppm per second at 75 MHz.

Two things about that fix are worth carrying. The per-segment fractions are
**averaged** rather than their numerators and denominators summed: the two are
identical to three decimals on anything power-stationary, and they part
company on a carrier that keys on and off, where averaging returns the duty --
which is what the unsegmented form gave -- and summing calls a carrier keyed a
tenth of the time "nearly bare" at 0.790. And **the threshold was re-derived
rather than kept**: every negative in the corpus rose (the highest is now
Mode S at 0.327 against FM's 0.145), 0.80 still sits 0.12 under the lowest
positive and 0.47 above the highest negative, and on the one block both
shipped callers hand it every verdict is unchanged.

`probe-ook` groups a capture into **all** its transmissions and says what the
modulation is; `probe-signal` narrows onto **one** busy window and measures it.
Both now find a bursty transmitter, and the reason they both can is
`signal_find_activity()`.

`probe-srd` carries on where `probe-ook` stops: the same transmissions, but
through the shipping decode chain -- slicer, runs, run-length histogram, chip
period, chips, Manchester violations, frames -- so a decode can be read stage
by stage. **The chip-period sweep is the part that earns it**, and it is a
sweep rather than a measurement for a reason: `srd_chip_period()` finds the
first significant mode of a histogram and returns one number whether or not it
is right, and only the neighbouring candidates say whether that number is a
minimum of anything. It is what showed that `srd_dsp.h`'s recorded "10-13% bit
errors" on the 2-FSK SRD remote control 2-FSK bursts was a transcript rather than a measurement:
the bursts violate the code 8 or 9 times in 378 chips and decode 164
consecutive bits cleanly. The real fault was that `srd_extract_frames()` kept
only the **longest** unbroken stretch and `srd_session_feed()` glued every
transmission of a press into one run stream -- the assembled program reported
1 frame over a capture holding 15.

The sweep then paid for itself twice, because it is also what showed
`srd_chip_period()` answering **23 us for a transmitter whose runs sit at 500
and 1000**. Its guard against noise was an absolute 20 us floor -- a
twenty-fifth of a chip for the OOK remote control, a third of one for the 2-FSK remote --
and excluding the runs under it leaves the *tail* of the noise population as
the first significant mode. **The fix is not a better floor.** Every mode is a
candidate now and `srd_chip_coverage()` chooses between them: the fraction of
a run stream's **time** spent in one- or two-chip runs, which is all a
Manchester coder can emit. Time and not count is the whole of it -- a
threshold crossing on noise is a short run and there can be thousands, so by
count they are the population and by duration a rounding error. Measured over
39 real transmissions, 38 score 91.1% to 99.8% at their own period and the
one this was written for scores 24.1%, so the threshold sits at the geometric
middle. **A period that explains nothing is refused**, which matters only
since the extractor started reporting every legal stretch: before that a
wrong period read as silence, and after it, as three frames of nothing.

**`probe-signal` used to read a fixed prefix and so did every function it
calls** -- `SIGNAL_COARSE_PAIRS` is 32.8 ms, `SIGNAL_BURST_SAMPLES` 131 ms, and
`signal_report.c`'s own `MAX_PAIRS` was 2.00 s -- so a transmitter that speaks
once per button press was outside all three windows, and the answer came back
`no carrier` with a confident wrong frequency attached: given 32.8 ms of noise
the coarse search returns the **bottom edge of its own search window** and the
fine stage refines that. A 434 MHz capture holding four transmissions at 47-57
dB over the floor was reported empty and re-recorded for nothing.

**Neither constant was raised.** `signal_find_activity()` scans the whole
buffer in 2 ms chunks, keeping no samples, and says where the band is busy;
the caller then measures that window. Raising the caps instead would slow
every shipping measurement to serve a case most callers do not have, and the
burst cap's stated justification -- *a burst pattern is a property of the
signal that a longer look does not change* -- remains correct for the signals
it was written about. It is deliberately **not** inside
`signal_find_carrier()`: a caller measuring a continuous carrier should not pay
for a whole-buffer scan, and a caller comparing a signal against its controls
has to be able to say which window each answer came from.

**The `looked at:` line is the actual fix**, and it is printed in every case.
The old output could not tell "measured, and there is nothing" from "did not
look where it is", which is what made a wrong answer a confident one; an
absence is falsifiable now. `SIGNAL_ACTIVITY_BUSY_DB` is **12.0** and was
measured from both ends: SRD remote control transmissions read 32.1 and 35.9 dB over the
buffer's 25th percentile, genuinely empty controls 6.8 to 7.7, Mode S 8.8 to
10.0 and a bare carrier 2.9 to 3.9 -- so every existing caller stays `uniform`
and bit-for-bit unchanged. **6.0 dB was tried and was wrong**: it narrowed
empty controls onto a 2 ms sliver of noise whose envelope statistics then
refused for want of samples, a *worse* control than the bug. A window shorter
than `SIGNAL_COARSE_PAIRS` is padded around its centre and clamped, which is
what makes the asymmetry safe -- a false positive lands on an arbitrary
32.8 ms of noise, which is what the prefix was anyway. `MAX_PAIRS` is a
ceiling rather than a default now, sized from the file and reported if it
bites.

Its contribution is finding the window, not measuring it. Having grouped the
capture into transmissions it hands one to the *shipping*
`signal_find_carrier()`, `signal_find_bursts()` and `signal_envelope_stats()`,
and then repeats all three on an equal-length window at t = 0 -- the control,
and what `probe-signal` is really reporting on. Same file, same code, same
window length, **58 dB apart**. It then answers what the modulation is: a
bimodal envelope histogram is on-off keying, a unimodal instantaneous-frequency
histogram over the ON samples refutes FSK, and a run-length histogram gives the
chip period directly, which on a bursty signal is the only trustworthy route to
it -- a blind symbol-rate search cannot tell a symbol rate from a frame rate,
as `signal_probe.h` already records.

`docs/srd-remote-control-ook-capture-and-decode.md` is the worked example end to end, and
`.scratch/srd-434-decode/issues/01-*` is the `signal_probe` fix it drove, now done.

`probe-tone` asks whether a clock-coherent tone is at one frequency, and whose
clock it is. It was a shell one-liner written about a dozen times in one
afternoon -- sweep a window, find the candidate, subtract -- and every number
of that campaign landed in a transcript rather than a ticket, which is what
`AGENTS.md` says a repeated scratch script is for.

```sh
make probe-tone FREQ_TONE=150M                    # crystal from the config
make probe-tone FREQ_TONE=480M APPLIED_TONE=0     # sweep uncorrected
```

**It reports the candidate nearest *each* hypothesis and not the one nearest
the nominal**, which is the trap it was written the wrong way round first: the
two predictions sit either side of the nominal and can be tens of kilohertz
apart, so nearest-to-nominal picks another signal whenever one is closer. Asked
about 480 MHz it reported a candidate 5.4 kHz below and called it unexplained,
while the coherent tone sat 15.1 kHz above. It is the same trap
`reading_origin.h` documents for channel rasters -- the hypothesis decides
where to look -- and it is worth knowing that it bit twice in one file.

`probe-survey-threshold` answers a different kind of question: what a survey of
*nothing* reports. Pure noise through the real transform and the real fold, at
every fold depth a sweep can have, and the answer is no candidates at any bar
down to zero -- which is what ADR-0017 rests on and what ADR-0013 assumed the
opposite of. It is also a warning about where that leads: knowing noise is not
the constraint is not the same as knowing what is, and ADR-0017 records three
replacements for the candidate threshold that were built, measured on air, and
put back.

```sh
make probe-survey-threshold                 # and DRAWS=12 for more of them
```

**A second receiver is coming, and the gate against it is a format the
program cannot yet read.** `.scratch/device-model/` is the spec; ticket 01 is
done. `scripts/rescale_capture.c`, behind `make rescale-capture`, writes an
8-bit capture into the 16-bit container a 12-bit device delivers, and
`check-sample-format` asserts the two arrive as **bit-identical** floats --
identical, not close, because `(byte - 127.5) * 16` is exact and 2040 is
exactly 127.5 times sixteen.

```sh
make check-sample-format                    # rebuilds build/testfiles16/ first
make rescale-capture FILE_RESCALE=captures/x.bin OUT_RESCALE=/tmp/x16.bin
```

That float comparison settles the whole program, which is why no capture is
decoded twice to establish it: **there is exactly one byte-to-float seam**,
`sdr_dsp_convert_iq()`, and everything downstream takes floats -- the
byte-taking `fm_discriminate()` survives with no caller outside tests. Identical floats means
identical answers by construction rather than by measurement. Both halves of
that comparison now go through the shipping converter rather than a harness.

**Full scale is the profile's, and it is nowhere else.** `grep -n '127\.5'
src/` returns comments and `device_profile.h`'s own two format functions.
`sdr_dsp_convert_iq()` takes a profile and reads the container, the full scale
and the bytes per pair from it; clipping, headroom and the transform's scale
read the same number, `lte_reference_power()` takes it for the two dBFS
readings that need it, and the scatter view normalises by it.
`PHYSICAL_MAGNITUDE_MAX` -- 127.5 root two, an 8-bit number that lived beside
a block size in `acquisition.h` -- is now `device_magnitude_max()`, a fact
about the container. **The floats stay in the device's own counts** and are
deliberately not normalised, because clipping means "at the ADC's rail" and a
rail is a count: a 12-bit part clips at 2047.5, nowhere near its container's
32767.5. `SPECTRUM_TOP_DBFS` stays a display constant, and is dB relative to
whatever the profile says full scale is -- which is what it always meant.

**Full scale of that corpus is 2040.0 and not a 12-bit part's 2047.5**, and
the ticket asked for 2047.5. It is the ordinary shape of a wrong claim beside
right arithmetic: 2047.5 is correct for an AD9361 and wrong for these files,
which hold 8-bit samples shifted left by four. Normalising by it agrees with
**none** of the 256 byte values and is off by up to 3.7e-3 -- 366 times the
1e-6 the ticket allowed -- so the check as specified would have failed on
every capture and read as a decode fault. `test_the_full_scale_that_matters`
pins both directions so nobody restores it.

The corpus is generated and never committed: `build/testfiles16/` is a
prerequisite of the check rule, and nothing in `testfiles/` is touched.

**The built program reads both corpora now, and the answer is a finding.**
`capture_sidecar.h` reads the container out of a capture's sidecar -- a
missing or silent one is the house 8-bit convention, which is what every
capture was -- so `check-pipelines` runs all six captures twice, under
"A wider container". **Every identity is unchanged**: BSIC 59, cell 28 with 2
ports, colour 17 and LA 4375, station 0x8343 `TSF`, the CPR positions. The
decoders are scale-invariant, exactly as the relative-threshold argument said.

**A block is `SAMPLE_BLOCK_PAIRS` -- 131072 pairs -- and not a byte count**,
which is what makes that true. dump1090's block was 262144 bytes *and* 131072
pairs for as long as this program had one sample container, and the day it had
two those stopped being the same number. Defined in bytes, a four-byte
container covers 32.8 ms instead of 65.5, and it cost two measured things:
LTE read 55 Master Information Blocks instead of 28 and paid **55% more
processing time** for twice as many half-length blocks, and `gsm_arfcn_69`
dropped from seven broadcast messages to two, losing System Information 3 --
the one carrying MCC, MNC, LAC and Cell Identity, which is the answer this file
pins.

The GSM mechanism is worth knowing because it is not the obvious one. Four BCCH
bursts span about 18.5 ms and fit in 32.8 ms comfortably; what does not fit is
four bursts **after the SCH**, which is `gsm_read_broadcast()`'s own refusal --
"the block ran past the end of this sample block". Eligible SCH decodes went
*up*, 9 against 7, because there were twice as many blocks; the conversion
collapsed, 7 of 7 to 2 of 9.

Both are gone. `acquisition_block_bytes()` is `SAMPLE_BLOCK_PAIRS` times the
container's width, `SAMPLE_BLOCK_BYTES_MAX` sizes the three block buffers for
the widest container this carries (`SAMPLE_MAX_BYTES_PER_PAIR`, 4 -- anything
wider is refused rather than overrunning them), and both corpora now produce
**byte-identical output**: 107 lines, every field, the only difference being
the wall clock in the ADS-B timestamps. It costs 768 KB across three buffers.
`check-pipelines` asserts the broadcast messages and the message count, so a
return to counting blocks in bytes fails there and says why. `.scratch/device-model/issues/09-*` carries the
decision it forces: "the block stays dump1090's" does not say *dump1090's
what*, its 262144 bytes or its 131072 pairs, and those were the same number
only while there was one container.

`src/core/device_profile.h` is the contract those tickets fill in: the facts that do
**not** transfer between receivers -- format and full scale, bytes per pair,
tuning and rate reach, the gain model, whether ppm drifts, the reference clock,
the retune settle. It is **data, not a vtable**; function pointers wait for a
second backend to satisfy them (ticket 07), because an adapter with one
implementation is a pass-through. No driver header, no GUI header, no `struct
app`. `backend_rtlsdr.c` builds one at open and `survey_bands.h` takes the
reach from it.

**The reach is the tuner's, and the profile said otherwise until a second
dongle was plugged in.** `device_profile_rtlsdr()` hardcoded 24 - 1766 MHz for
every device: an R820T's. An E4000 board records at 1900 and 2100 MHz and
refuses 40, so the band picker was offering it short wave, CB and band I
television it cannot tune while withholding 1766 - 2212 MHz it can. librtlsdr
reports the part and this file already asked, using the answer only to spell a
name. `enum device_tuner` and `device_tuner_reach()` now decide it, and an
unknown tuner gets **0 and 0** rather than a default, for the same reason
`device_default_full_scale()` refuses S16. `.scratch/device-model/issues/14-*`
has the measurements.

**The band picker follows from the same fact.** `lte_reachable_band()` was the
literal `{ 28, 20, 8 }`, drawn as three buttons by the LTE view and
Calibration and reachable by no check at all.
`lte_bands_reachable(lower, upper, out, max)` answers it from the profile,
ascending by frequency, and a band counts only when its **whole** downlink
fits -- half a band is a sweep that tunes where it cannot hear and reports an
absence it never tested. An R820T gets 28, 20, 8; an E4000 gets those and 3
and 1; a capture gets **none**, and the two panels draw zero buttons with the
scan button moved up to meet them. `view_lte_bands()` is the one accessor, so
the two panels cannot come to disagree the way two copies of a literal would
not have.

**Two tuners have reach holes their bounds cannot express** -- an E4000 does
not lock between about 1107 and 1246 MHz, an FC2580 covers 146-308 and 438-924
-- which is the rate-hole problem on a second axis. Still represented as a
plain low and high, deliberately, and now with three instances behind the
question rather than one.

**`full_scale` is carried rather than derived from the format, and that is the
finding, not a convenience.** Ticket 01's rescaled corpus and a real 12-bit
part are both `SAMPLE_FORMAT_S16` and rail at 2040.0 and 2047.5 respectively,
so a profile deriving full scale from its format would have to pick one and be
wrong about the other. `device_default_full_scale()` therefore returns **0 for
S16** -- a caller that gets it has to go and find out, which is correct, and a
default there would quietly have supplied 2047.5 to the corpus it disagrees
with everywhere.

The check pins each field against the constant it will replace --
`SURVEY_TUNER_LOWER_HZ`, `SURVEY_SETTLE_SECONDS`, `RECEIVER_REFERENCE_HZ` --
by including those headers rather than restating their numbers, so the two
cannot drift apart while both exist.

**`acquisition.h` used to be the one it could not include, and no longer is.**
That sentence stood here after ticket 07 put `<rtl-sdr.h>` behind
`backend_rtlsdr.c`, and by then **no header in `src/` included it at all** --
`app.h` only records that one used to. A translation unit including
`acquisition.h` compiles `-Wall -W` clean and links with `-lm` alone, which is
why `check-acquisition` can drive the worker at all. Left standing it was
worse than untidy: it is a *stated reason not to attempt something*, and it
was cited against building a hardware-free check over the receiver's
transitions -- work that turns out to be reachable today
(`.scratch/deepening/issues/10-*`, Phase 2). A stale refusal costs more than a
stale fact.

One thing the profile deliberately cannot say: **librtlsdr's rate range has a
hole in it** -- 225001-300000 and 900001-3200000 Hz, with nothing between --
and `rate_min_hz`/`rate_max_hz` cannot express that. Nothing here tunes into
the gap (2.0, 2.048 and 1.92 MS/s are all in the upper span), so it is left as
a known limitation rather than a representation invented for one device.

What the DSP costs, against the 65.5 ms of signal one block covers:

```sh
make bench-dsp                              # as built, no -march
make bench-dsp BENCH_ARCH=-march=native     # with this machine's SIMD
```

The answer as of this writing: the Scope path uses about 7 ms of the 65.5,
the GSM view about 22, and `-march=native` changes none of it beyond noise.

**gcc, not clang, and that was measured too.** Alternating three runs each,
clang 22 against gcc 16 at `-O3`: the GSM SCH decode 20.3 ms a block against
15.2, the LTE cell search 16.1 against 10.1, every cell on a carrier 27.6
against 20.3 -- 33% to 59% slower on every stage that matters, and slower on
the small ones too. It produces no diagnostic gcc does not, so it is not
earning its place as a second opinion on warnings either. Where clang *is*
worth running is as a second implementation, and it has now earned that
twice over: `make CC=clang check` passes **all 55 suites**, and the one it
used to fail paid for itself.

That was `check-lte-dsp`'s two-cell fixture, and this file recorded it as a
fragile check sitting at the edge of what the search can do. It was neither.
`fill_other_traffic()` drew both bits of every QPSK symbol as two `rng_next()`
calls **in one argument list**, where evaluation order is *unspecified* -- not
undefined, which is why gcc with `-fsanitize=undefined,address` had nothing to
say about it -- so the two compilers built **different carriers** and got
different answers about them. A second implementation is what tells that from
arithmetic; nothing else here could have. `.scratch/two-cell-fixture/` has the
stage hashes, and the lesson generalises past one line: **a side effect in an
argument list is a fixture that depends on the compiler**, and a suite whose
fixtures do that is measuring the toolchain.

The fix to the check is worth as much as the fix to the fixture. Once both
compilers built the same carrier, the old fixture separated two cells on
neither -- because the level was never the variable. Over forty draws of the
interfering traffic, two cells come back on 19 at equal power, 20 at -0.7 dB
and 15 at -1.4 dB, so there is no level with margin to move a single fixture
to. **The fixture is a population now**: sixteen carriers with the same two
identities and different traffic, asserting the rate against a floor of four,
and asserting absolutely that a pair reported is never the wrong pair -- 54 of
54. `make probe-two-cell` is the harness, built from the check's own
translation unit because a copy of a fixture is a second fixture: an earlier
standalone copy reported zero cells at every level, having left
`twiddles_init()` behind in the suite's `main`.

**`-O3` is the default and one stage is why.** Measured three times each,
alternating so a drifting machine cannot fake it: the GSM SCH decode goes from
20.4/23.1/21.7 ms a block at `-O2` to 14.5/15.8/15.7 at `-O3` -- about 30% off
the largest single stage, 33% of a block down to 23%. Everything else moves
within noise, the LTE cell search and the spectrum's transforms included.
Nothing was over budget at `-O2`, so this buys no capability; what it buys is
headroom, and headroom is not free here because ADR-0002 has a slow renderer
*drop* blocks rather than lag -- a machine slower than this one loses decodes,
and the biggest stage is where that starts. The whole suite passes at `-O3`,
real-capture invariants included, and there is no `-ffast-math`.
LTE is reported against its own budget, because 131072 pairs at 1.92 MS/s is
68.3 ms rather than 65.5: the cell search costs about 24 ms of it -- 17 for the
PSS correlation over every half-frame against three roots, the rest for the
secondary sequences and the integer frequency sweep -- and the Master
Information Block about 5 more.
See `docs/liquid-dsp-sdrprobe-assessment.md` for the numbers and for where the
time would come from if it were ever needed.

**Scope resolution** in the Settings panel steps the Scope's transform size
through the powers of two from 256 to 16384, and says what each costs: a
longer transform buys resolution and spends averaging, because the window
count is `pair_count / size`. It is honoured **only while the Scope owns the
spectrum** — `screen_scope_owns_spectrum()`, asked every block rather than
reset on a screen change, because the survey, both band scans and
calibration read the same array and their floors were chosen against
977 Hz bins. Calibration is not a tab to the server, so a test on the tab alone
would hand it whatever the Scope had chosen. `--fft points` sets it from the
command line.

**The Scope header has a stepper for the same value and it changes this run
only; the Settings panel is the one that persists it** to `fft_size` in the
config. One click on a chart is easily an accidental one and should not decide
what the program opens with tomorrow, whereas Settings takes an Apply. Applying in Settings keeps whatever the header last
chose, so the two never fight -- and `config_set_fft_size()` has exactly one
caller, which is what keeps that true.

**Show charts** opens a decode view's analysis. The TETRA one draws the phase
steps and how much of each 255-symbol slot repeats; its header carries the
funnel, because bursts without parity is a coding fault and no bursts at all is
tuning or band.

Seeing what the page drew, without a person to look, is `make screens`; the
`screenshot` skill in `.claude/skills/` says how to reach a state it has no
recipe for. A picture is for seeing that something drew; for reading values off
it the headless paths below are exact.

Running the app without hardware — always prefer this over asking for a dongle:

```sh
./sdrprobe --file testfiles/adsb_modes1.bin   # paced, looping playback
./sdrprobe --view adsb --duration 20          # open on a tab, quit by itself
```

Checking a capture decodes, with nothing to click — the fastest
way to see whether a change to the DSP helped or hurt:

```sh
./sdrprobe headless --file testfiles/gsm_arfcn_73.bin --arfcn 73 --decode --once
./sdrprobe headless --file testfiles/adsb_cpr_pair.bin --technology adsb --decode --once
./sdrprobe headless --file testfiles/tetra_cc17.bin --technology tetra \
    --sample-rate 2000000 --decode --once
./sdrprobe headless --file testfiles/fm_rds_tsf.bin --sample-rate 2048000 \
    --frequency 89.5M --technology fm --decode --once
./sdrprobe headless --record-seconds 2 --technology adsb   # live capture + sidecar
```

Walking an LTE band without a browser -- the scan is otherwise a button, and a
button is not something a script can press:

```sh
./sdrprobe headless --lte-scan 20          # any band the receiver reaches; ~170 s for 20
```

One `cell` line per identity found, a `sib1` line under it, an `si` line under
one that read (5G, and the blocks it lists), then a summary. A
channel is listed when a
cell's broadcast reads, or when one identity is seen twice in its three to five
looks, each identity counted on its own. A confirmation pass then revisits each
entry: it stays if it reads or is seen twice in five, gives way to another cell
that reads there if it never has or does not come back, and is otherwise
dropped, which the summary counts. **A second cell of a
carrier is listed too when its broadcast reads twice** in the twenty looks the
pass goes on for. Those looks also search under the cells that read
(`lte_cells_read()`). The line ends in `read` or `unread`, and before that carries
the PSS correlation and the SSS margin, so a weak survivor can still be told
from a solid one.

**The three passes are one machine**, `src/tech/lte_scan_session.{c,h}`, which
the LTE tab, a calibration's band scan and the scripted ones drive through
`lte_runtime.c`. Auto calibration runs its sweep alone, from `startup_session`, and
stops at the first cell that holds.
It says where it wants the receiver and is told whether it got there, as
`survey_session` is. A tuning the receiver refuses ends the first two passes
with a sentence in `app->lte.scan.problem`: the page shows it beside the list,
and `--lte-scan` prints it and exits 1, as it does when acquisition fails. In the
last pass that cell alone is marked `refused`.

**The last pass asks each cell left whose it is**:
it finds the cell again, borrows the whole-cell rate for its SIB1 and gives it
back. A `sib1` line under each `cell` has the band and operators, or one word
for why not. The page's list has the tracking area and cell identity too, so
**a picture of the LTE tab after a scan names masts**: never commit one. The
report does not carry them. A calibration's scan has no such pass.

And a 5G band, which a survey cannot show: a synchronisation block is up for a
fraction of a millisecond in every twenty.

```sh
./sdrprobe headless --nr-scan 78           # 3.3-3.8 GHz, about 35 s, B210 only
./sdrprobe headless --nr-scan 28           # or 1, 3, 7, 38: a few seconds each
./sdrprobe headless --nr-scan 78 --file captures/x.bin --frequency 3619M
```

One `cell` line per identity, ending `read`, `unread` or `unasked` (the scan was
stopped, or the capture ended, before it could be settled), a `mib` line and a
`sib1` line under each that read, an `si` line with the blocks that SIB1 lists,
then a summary. **The operator is in the
`sib1` line**, from a last pass that looks at each frequency again at 30.72 MS/s:
`read` with the band and operators, `unread` after eight looks, `unasked` when
the scan ended before that or a capture is at less than 30.72, or
`absent` when the cell sends none. A capture at 30.72 needs `--sample-rate 30720000`.

**Bands 1, 3, 7 and 28 send their block at 15 kHz**, which takes 7.68 MS/s, and
38 and 78 at 30, which takes 15.36. SIB1 is read at either, always at 30.72 MS/s
because its control channel may be 17.28 MHz wide, and only when it is at its
block's own spacing: 15 with 30 is not covered and says `unasked`. At 15 kHz the
eighth symbol of a slot has a longer prefix as well as the first, and the
control set numbers mean other shapes (38.213 table 13-1, not 13-4). Read on
air here: 783.75 MHz is 268-03's, 772.85 is 268-01's and 2155.35 is 268-06's.
Cell 144 at 760.95 is 268-06's, barred, and sends it once in 160 ms with no
repeat. **Something 90 times as strong is on the second of the two symbols that
say where it is**, so each symbol counts for one over its own level
(`symbol_weight()`); added up as they came it said `unread` for ever. Cell 146
sends its own in the same slot, under 144's, and reads once that is **taken out
of the samples** (`nr_sib1_remove()`). In each look what reads is taken out
while another cell there has not, and then those are asked once more: the search
does not order cells by level. **The search passes a cell by when one of its
own mast is over it**, since both send their block at the same instant: 146 was
in 1 look of 8 that way. `nr_cell_search_all()` asks at each found cell's place
for the likeliest identity of the other roots and for the ones already listed,
and takes one only if its broadcast reads. **Looks for SIB1 are spaced, not taken as
fast as they come**: at about 330 ms apart, two of the 160 ms cycles, all eight
could be at the half with nothing in it. `nr_scan_sib1_due()` puts each 100 ms
further round. **Whether a cell has one is in its broadcast**: a
subcarrier offset of 23 or less points to it, and above that it says there is
none here and sometimes where (`nr_mib_near()`, 38.213 section 13). Here 760.95
MHz carries cell 930, which has none.

**The 5G tab is the same scan**: `src/tech/nr_scan_session.{c,h}` says where each
look is and lists what was in it, and `nr_scan_step()` moves it, which both the
serve loop and the headless report call: it searches one look at most and never
waits for samples inside a call. A recording served to a page goes round, so a
scan of one ends after its length: asking again has to be of other samples. The
page lists each cell's operators, tracking area and cell identity, and a panel
beside the list has the rest of what one cell said. **Between scans it stays on one
cell**, the strongest or the row picked, and measures it twice a second
(`src/tech/nr_watch.h`). The level is one block's and a cell's blocks differ:
at 3620.64 MHz cell 402's first is 12 dB over its second, and the reading
jumps between the two. **A picture of that tab over
a live scan or either 30.72 MS/s capture names masts**: never commit one.
`--nr-scan` and the debug log do not carry them either.

A cell that reads stays. Any other is asked about again in other samples and
stays if it then reads or comes back twice in three, since chance passes the
search in about one look of 25 at noise but names a different identity each
time. `make probe-nr` prints a recording look by look and period by period,
frame numbers included. The search needs 7.68 MS/s or 15.36, so an RTL-SDR is refused.

`make probe-nr-sib1` prints how **whose cell it is** gets read, place by place,
from a recording at **30.72 MS/s**: the downlink control information in control
resource set 0 (`src/tech/nr_control.c`), the shared channel it points to
(`nr_shared.c`, with the LDPC code in `nr_ldpc.c`), and SIB1
(`nr_sib1_message.c`). Here 3564.48 MHz is 268-01's, 3620.64 is 268-03's and
3727.20 is 268-06's, all in band 78. The tracking area and cell identity are printed only
with `SHOW_SIB1=identity`: they name a mast, so do not commit them. `--nr-scan`
never prints them.

**A cell's repeats are added up** (`struct nr_shared_sum`), and have to be: at
3727.20 MHz they go through four different parts of the code, and alone 1 block
of 66 reads where added 62 do.

Carrying the channel from one symbol to the next needs the tuned frequency
(`centre_hz`), because a 5G cell restarts its carrier's phase at every symbol.
With it 15 MHz out, 13 of 73 blocks read alone where 57 do.

And WiFi, which needs 20 MS/s, so the B210:

```sh
./sdrprobe headless --wifi-scan 2.4                   # channels 1 to 13, ~10 s
./sdrprobe headless --wifi-scan 5                     # 36 to 140, 19 of them, ~19 s
./sdrprobe headless --technology wifi --decode --frequency 2437M --duration 20
./sdrprobe headless --technology wifi --decode --once --file testfiles/wifi_ch11.bin \
    --frequency 2462M
```

One `network` line for each access point, then counts of devices, frames and
how the channel was used. **No name and no address unless `--wifi-names` asks**
(ADR-0033): with it they are other people's, so never commit or paste that, nor
a picture of the WiFi tab over a live channel. They are never in the debug log.

**The band is the one of the channel listened to**, and Scan walks that band
alone. At 5 GHz 802.11b is not looked for, and most data is wider than the
20 MHz heard, so more of it is logged as header not read.

`src/tech/wifi_stream.c` finds frames in the samples, `wifi_ofdm.c` and
`wifi_dsss.c` read them, and `wifi_frame.c` says what they hold. A frame is
believed when its 32-bit check passes. 802.11n, ac and ax are named and timed
and not read. `wifi_session.c` keeps the networks, the devices and the last 500
frames, **each cut where the program stops reading it**, which for a data frame
is its header, so no contents are ever in memory to leak.

Its samples come from the ring by position and not from the block slot
(`src/runtime/wifi_listen.c`), since a block is 6.55 ms at this rate and one
missed would cut a frame. More than 0.25 s behind, it goes to the newest and
**counts what it passed by**, which the tab and the report say: that time is
not quiet air. One thread is enough here, at about half of a core on a
busy channel; a channel full of frames at 54 Mb/s would take three.

`make probe-wifi` walks a recording stage by stage, and `make screens
NAMES="wifi wifi-charts"` photographs the tab over `scripts/wifi_planted.mjs`.

Reading a band survey without a browser — the only way an agent can see what
the survey found, since a sweep is otherwise reached by clicking:

```sh
# a capture holds one tuning, so its survey is one step and repeats exactly
./sdrprobe headless --file testfiles/gsm_arfcn_69.bin --frequency 948.4M \
    --survey --once
# a receiver sweeps whatever range it is given
./sdrprobe headless --survey --survey-range 470M:690M --survey-dwell 0.2
```

Surveys accumulate rather than scroll past: `scripts/survey_tool.py` turns that
output into a JSON under `surveys/`, reports one grouped by allocation, and
diffs two -- refusing outright when the two were taken at different sites. The
data is gitignored, the same as `captures/`: a sweep is one location with one
antenna and nobody else's baseline. `docs/band-surveys.md` is the format, and
the `rf-environment` skill is the analysis over them -- what is known, what is
new, and the two gates a candidate technology has to pass before anyone writes
a ticket for it.

The antenna and the site persist between runs (`--antenna`, `--site`, kept in
`~/.config/sdrprobe/config`), because they describe the installation rather
than a run and a survey that cannot say what it was taken with is not
comparable to anything. The survey view has both as fields and a **Save
survey** button beside them, writing the same JSON the script ingests; it
refuses while the site is empty rather than saving a sweep labelled nothing.

**Watch** keeps the survey sweeping, folding each sweep into the site's history
and reporting what appeared and what went quiet (`--survey-watch <n>` from a
script). It is what makes the history worth having: the history counts, per
signal, how many of a site's sweeps in each hour heard it, so a signal whose
absence follows the clock is `by hour` rather than merely `on/off` --
a distinction no single sweep and no count of sweeps can reach.

**The survey is a tab of its own.** The Viewer opens on Scope, or where `--view`
or `--survey-range` says. It was a fifth Scope view reached by a button, and that put it inside
the wrong thing: the four Scope views draw whatever the receiver is pointed at
and this one walks the receiver across a band. Under Scope it also inherited
Scope's numbered options — 1 magnitude, 2 spectrum — which name screens it has
nothing to do with. `enum active_tab` is Survey, Scope, Decode.
Its candidate list carries each maximum's width and shape (`src/core/survey_carrier.h`)
and what the site has heard of it -- new, steady, on/off, gone
(`site_history_seen()`).

**A candidate's mark says which of four things it is**, in the chart and in
the list, because one filled dot for everything made a spur, an empty
frequency and a broadcast station identical on the screen where telling them
apart matters most. A **filled dot** is a candidate with nothing known against
it; a **cross** (`*` in the list) is the receiver's own comb; a **hollow dot**
(`~`) is a frequency where the confirmation pass found a prominence and
nothing else; and a **cross with a dot in it** (`*!`) is on the comb *and*
reads displaced, so something real is there. That fourth shape exists because
the chart draws one mark per peak and both obvious resolutions are wrong -- a
plain cross tells a reader to stop looking at the one candidate they should
look at, and a plain dot silently discards a mark the operator has learned to
read (`.scratch/reading-origin/issues/01-*`). `survey_mark_of()` is the precedence -- empty wins over
receiver-like, because "there is nothing here" is what a reader acts on -- and
the caption counts what it drew rather than what the sweep thought, because a
caption that disagrees with the picture above it is worse than none.

`docs/receiver-artifacts.md` is the reference for those marks: every algorithm
behind them, every formula, every adjustable parameter and what constrains it,
with a worked example of each. Three of the parameters are not free --
Rayleigh's 0.5227 is `sqrt(4/pi - 1)` and changing it means comparing against
something that is not noise, `READING_SEPARABLE_TOLERANCES` is the condition
for two intervals to be disjoint rather than a threshold, and
`RECEIVER_COMB_MAX_FRACTION` bounds every comb tolerance, where loosening it
produces flags with no evidence rather than more flags.

**Where a candidate reads is the second kind of evidence, and it contradicts
the comb as often as it corroborates it** (`src/core/reading_origin.h`). An
uncalibrated receiver does not report a frequency vaguely, it reports it wrong
by a known amount: with a crystal error `k` and a correction `c` in force, a
tone at true frequency `f` comes back at `f/(1 + k - c)` -- the tuning cancels
out of that exactly, since one crystal clocks both the synthesiser and the ADC.
A tone generated from the receiver's own reference is at `f_nom*(1 + k)` to
begin with, so uncorrected it reads at **exactly its nominal** however far out
the crystal is. The two hypotheses are `f*k` apart -- about 4.1 kHz at 132 MHz
here -- and **the correction does not narrow that by one hertz**; it only
swaps which of them reads on the nominal. One subtraction, no second room and
no second receiver.

**The sign is the negation of the number `cal-measure` prints**, and ticket 11
had it backwards. `observed_ppm -31.84` is the *residual*,
`(measured - expected)/expected`; the crystal error is `+31.84`, so this
reference is **fast** and an uncorrected reading of a real transmitter comes
back *low*. Every "reads exact, therefore clocked here" verdict survives the
correction -- being at the nominal cannot care which way the other hypothesis
lies -- but the airband's one external carrier is on 132.066667 rather than
the 132.058333 the ticket names.

It settled three things nothing else could. 135.000 MHz was recorded as "a
real AM carrier" and reads 61 Hz from exact where a transmitter must read
4.2 kHz off, so **four** of the airband's six strongest signals are the
receiver rather than three. 150.0009 MHz fits no modelled comb and still reads
exact, which is `SURVEY_SUSPECT_UNEXPLAINED` -- the flag that stops
"unremarked" meaning both "asked and answered nothing" and "nobody asked". And
94.4 MHz, the loudest FM station here, sits on the fine comb by coincidence and
reads 2.9 kHz **high**, so the coherence test declines to flag what the comb
flags -- the comb's mark is left standing, because this adds evidence rather
than silently overruling a mark an operator has learned to read.

**A crystal error of zero is a refusal, and a calibrated receiver is not in
that case.** It is zero for a receiver nobody has calibrated (the error is
unknown) and for a capture (a file does not carry its recorder's crystal). The
first version of this took **one** number, `calibrated - applied`, reasoning
that a corrected receiver has nothing left to displace anything by -- and that
made the whole measurement **dead code in the shipping program**, which
restores and applies a stored calibration at startup, while every unit check
stayed green because a unit hands the number in. Correcting the ppm *inverts*
the discriminator rather than removing it, so both numbers are inputs. The
tolerance is
**one bin of whatever measured the candidate** and emphatically not
`RECEIVER_COMB_TOLERANCE_HZ`: 25 kHz is cheap against a 14.4 MHz comb spacing
and would not loosen this test but abolish it, wanting a carrier at 1.6 GHz
before any verdict was available, with a green suite throughout.

**Three grids are asked, and a service raster answers only half the
question.** The two combs and the octave chain (`src/core/clock_chain.h`, f/2f/4f
and never 3f) may answer both hypotheses; a **channel raster** from the band
plan may answer only *external*, because a channel grid says where a
transmitter may sit and "a tone clocked by this receiver that happens to land
on an airband channel" is not a hypothesis anybody holds. The arithmetic is
`RECEIVER_COMB_MAX_FRACTION`'s with different numbers: at 8333 Hz spacing and
a pass's 977 Hz tolerance a reading lands within tolerance of *some* channel
**23% of the time**, against 0.12% for the 1.6 MHz comb. It was found on air
-- a noise maximum refuted 0 of 6 came back `clocked-here` because its centre
sat 433 Hz from where a coherent source on airband channel 1990 would read.

**The raster lives in its own table** (`struct band_plan_raster`), not as two
fields on all eighty `band_plan_entry` rows -- which would each carry two
zeroes to stay `-Wall -W` clean and bury the one that matters. Only an
allocation with **no decoder** may have one: `gsm_arfcn_hz()` and `fm_scan.h`
already own those grids, and a second statement here could disagree with the
module that decodes it. `check-band-plan` asserts both -- every raster names a
real allocation by its exact lower edge, and that allocation has no decoder.

**It was verified on air rather than by the suite**, which is the only thing
that could have caught either fault. With `calibration ... 32 ...` in force a
128-137 MHz sweep read the three known comb families at 131.204163, 129.604553
and 136.005188 against a model predicting 131.204198, 129.604147 and
136.004352 -- **35, 406 and 836 Hz**, each having moved four kilohertz from
where the uncorrected pass found it. The same run is what showed
`SURVEY_SUSPECT_UNEXPLAINED` firing on five refuted noise maxima: a noise peak
is narrow, so it carries `UNRESOLVED` like a tone does, and the flag now wants
a carrier and a verdict that is not `refuted`.

`docs/what-is-on-air.md` is the assessment over all of it: every allocation,
what this program does about each, and where something was ruled out the
measurement that ruled it out. `.scratch/calibrating-the-flags/` was the open
question underneath it -- every threshold behind those marks was measured on
one dongle at one site and compiled in -- and it is **absorbed into
`.scratch/device-model/issues/08-*`**, where the comb half is now done: the
reference is `device_profile.reference_clock_hz` rather than a constant, and
`survey_comb_spacing_hz()` derives the comb from whatever it is handed.

**A source with no clock gets no comb tests at all**, which is the case a
capture is in: whichever receiver recorded a file had a crystal, but the file
does not, so nothing may attribute a comb to it. The two divisors -- a tone
every reference/2, a finer one every reference/18 -- were **measured on an
RTL2832U and are unverified anywhere else**; they are facts about that chip's
clock tree, not about reference oscillators, so measure before trusting them
on another part. Everything else in that table is relative -- a dB over a
local floor, a percentile, a fraction -- and transfers untouched.

The site and the antenna are combos over lists the configuration keeps
(`config_remember_site()`, `config_remember_antenna()`), because one place or
one antenna named two ways is two of them and levels only compare within one of
each. The antenna defaults to `telescopic`.

**Band...** beside the range fields fills them in from the band plan rather
than from memory: the allocations **this receiver** can reach, with the ones
that have a decoder behind them picked out, and a dwell chosen to suit the
width — half a second for anything under about fifty megahertz, down to the
default for the whole tuner. `src/core/survey_bands.h` is the arithmetic and
`check-survey-bands` asserts that nothing offered is out of the tuner's reach
and nothing reachable is left off.

**The reach is the profile's, and it is a filter rather than a fact about the
program.** 54 allocations on an R820T, 60 on a 70 MHz – 6 GHz part, and
**neither list contains the other**: a wideband device opens 2.4 GHz ISM, 5G
n78 and the 5 GHz RLAN bands, and loses everything below about 70 MHz — short
wave, CB, the 6 m and 10 m amateur bands, band I television. That asymmetry is
why `check-survey-bands` runs its both-directions property against *two*
profiles: a check against one device's numbers passes while the list offers
half of one and misses half of the other. The band plan itself now runs to
5875 MHz whatever is plugged in; it says what a band is *for*, and reachability
is a separate question (ADR-0015).

Under file playback the picker offers **one** allocation, the one the capture
sits in, because a capture's tuning range is the single frequency it was taken
at. That is deliberate — a sweep needs a live receiver and the view says so.

A sweep's peaks are grouped into signals by `src/core/survey_carrier.h` before
anything reads them: two maxima are one carrier when the power between them
never drops far below the lower of the two, and each carrier's extent runs to
the trough on either side rather than to a fixed number of decibels down --
which is what gives a weak peak a width that means something. Its `centre_hz`
is the middle of that extent and identifies the signal; `power_centre_hz` says
where the energy sits, and the two part company on a lopsided carrier.

**The tuning correction is kept per receiver *and* site**, and the survey
history per receiver, site *and* antenna — `src/runtime/installation.h`, ADR-0018 and
ADR-0022. A correction drifts and is measured against whatever reference a
place offers, so arriving somewhere the receiver has been calibrated restores
that calibration rather than the last one measured anywhere; and it
compensates *one crystal*, so a second receiver at the same site keeps its own.
Swapping a whip for a rooftop makes known carriers vanish and new ones appear,
and a history that could not tell that from a change on air would report it as
one. Gain is deliberately in neither key, so a presence claim survives an
ordinary gain adjustment.

**A value from before those ADRs is kept and not applied.** `known_site <ppm>
<label>` is the legacy shape and stays readable; `calibration <receiver> <ppm>
<site>` is the new one — a separate line, so an older build still reads the
file and so a legacy value stays visibly legacy rather than being silently
given an owner. **The survey history's twin of that promise was never built,
and ADR-0022 was amended on 2026-09-11 to say so**: `surveys/history-<site>.txt`
is inert, not an unassigned baseline waiting to be claimed. The program builds
one history name, `installation_history_path()`'s, so nothing opened a legacy
file and nothing offered one -- the three by-site entry points had no caller
outside `tests/` and are deleted with the clause. An operator who knows a
legacy file's provenance renames it, which puts the assertion where the
knowledge is; `check-installation` asserts the file stays inert beside a
receiver-scoped one. Claiming is the operator's
explicit act: `--claim-calibration`, with `--receiver-label` for a receiver
whose USB serial is missing or shared, which many of these dongles are. A
receiver with no identity is told so rather than offered a claim it cannot
make. `installation_commit()` is the one writer, where four call sites each
used to decide when a save was due. A sweep's JSON names the receiver too
(`receiver.id`, `null` when there is none), because a sweep that cannot say
what took it cannot be matched to a calibration or a baseline — and a
headless survey of a capture now says *"survey-history not kept"* rather
than reporting a baseline it did not write. A sweep's marks are claims from a tenth of a second each;
**Ask again**, or `--survey-confirm` on a scripted sweep, revisits each with six
blocks on the frequency, each measured on its own, and prints a verdict with
the count behind it -- `confirmed` when it was up in every look, `refuted` when
in none, and **`intermittent`** in between, which the saved JSON records per
signal alongside `unconfirmed` for anything nobody asked about. Intermittent is
the answer the mobile-satellite bands need: on 1600-1670 MHz a pass put four of
seven signals there, and every one of them would previously have been refuted
and barred from the site history for ever. The Viewer asks
only about what changed, since it has a history to lean on; a headless sweep
asks about **every signal it found**, because its output is the report. Above
1.5 GHz that is most of the answer -- one 1400-1766 MHz sweep found ten signals
and the pass confirmed one, while the same flag over band II confirmed all
twenty-four broadcast stations. The site is a combo: type a new
one, or pick one this receiver has been to before, from the list `config_remember_site()` keeps -- spelling one place two
ways makes it two places and nothing downstream can tell. Saving also folds the
sweep into `surveys/history-<receiver>-<site>-<antenna>.txt`
(`src/runtime/site_history.c`), which is what
lets the Survey tab tick the candidates this site has never heard, mark where
something it knows has gone quiet, and say under the cursor how many sweeps
ago. Matching uses the coarser of the two sweeps' bin widths; the reason is in
`site_entry.bin_hz` and it is not optional.

**A finished survey is a record before it is a screen or a file**, in
`src/survey_record.{c,h}`. Both the page's save and the headless report build
one from plain facts and then format it, so what a candidate *is* -- where it
was found, what it measured to, whether it resembles the receiver, which
allocation it falls in, and what a confirmation pass concluded about it -- is
decided once. It used to be decided inside `survey_store.c`'s `printf` loop,
where the two adapters could have disagreed about the same peak with nothing to
say so, and where the module that spells JSON owned the meaning of a candidate.

The measurement that said so was the store's own check: it allocated a whole
`struct app` to write one file. It builds a record now, `survey_store.{c,h}`
has no `struct app` in it at all, and `check-survey-store` links `-lm` alone
where it used to need librtlsdr headers. Both outputs are
byte-identical over the capture survey, the JSON apart from its clock.

**What the record decides, and the adapters only print**: that a candidate
takes the verdict of the carrier holding it -- a carrier's shoulders are maxima
of the same signal a few bins away, so asking at each maximum's own frequency
would leave most of a confirmed station's list unconfirmed -- the suspicious
and confirmed/intermittent/refuted totals, and the half-bin tolerance every
match is made with. `survey_tuning_from()` in `view.h` is the one place the
four facts a candidate needs are read out of `struct app`: where the receiver
was pointed, how fast it sampled, its reference clock and whether DC was
removed. Three sites used to assemble those separately.

Two things the modelling turned up and the checks now pin. **The dwell written
to a file is the session's, not the plan's** -- `struct survey_plan` carries a
`dwell_seconds` and the writer has always taken
`app->survey.session.dwell_seconds`; they agree on any sweep this program plans
for itself, and a record reading the plan's would change the file while every
other field agreed. And **a source with no clock gets no comb tests**: the
tuning carries 0 for a capture, and a default of 28.8 MHz there would flag a
recording's maxima as a receiver's own spurs with no receiver in the room.

**And the sweep itself is one machine now, in `src/survey_session.{c,h}`:**
idle to sweeping to confirming, with watching as a sweep that goes round again
and measuring as a look at one candidate. `survey_runtime.c` drives it for the
Viewer; `survey_report.c` prints it. Two refusals give it its
shape and both are what let the two copies drift apart before it existed: **it
does not touch the receiver** -- it says where it wants the tuning and the
adapter obeys, then reports whether the tuner moved
(`survey_session_retuned()`) or would not -- and **it does not read or write
files**, holding a `struct site_history` and saying when what it holds changed.
`struct survey_block` is the seam, so nothing in the machine sees `struct app`.

**Four things the two copies had disagreed about**, none reachable by any
check, because `make check` never runs a sweep and the answers a capture pins
are the ones a broken sweep does not change. The headless sweep **folded every
block it consumed**, settle or not -- about a third of everything it measured,
written into bins at frequencies nothing was transmitting on, while the window
had always obeyed the rule. A watch reported **`carriers 0`** for its first
sweep, because it folds the sweep in and clears the array to go round again
before an adapter reads the count (`watch_carriers` is the count belonging to
the sweep that was folded). The **`# confirm` header disagreed with its own
rows** -- the headless one promised five fields where its rows carried seven,
and the window printed no `kind` line at all. And the window handed
`spectrum_average` to a save, which every block rebuilds from scratch, where
the headless path handed a **peak hold over the whole capture**:
`survey_session_spectrum()` is the hold, and it refuses across a swept range
because there it belongs to whichever step was last.

**And five the extraction itself broke**, which is the argument for measuring
a refactor rather than trusting a green suite. Two came back from a live sweep
alternated against the old binary: **the settle is timed from the tuning, not
from the request** -- a retune flushes the pipeline and costs about a tenth of
a second, the whole of `SURVEY_SETTLE_SECONDS`, so timed from the request the
same band II sweep reported `settling 0` where it should report 13 -- and **a
step is over on its own clock once it has heard something**, where returning
early on "no block" cost a block a step, 39 over a 13-step sweep against 26.
That is why `update_survey()` is called **every frame** with
`spectrum_updated` as a parameter rather than as a guard: a *look* counts
blocks, because counting frames gave the confirmation pass six looks in a
tenth of a second, and a *step* counts time. The other three were one mistake
made three times -- reaching for `survey_session_clear()`, which forgets the
sweep, where the thing to forget was the measurement. The worst of them had
**Reset zoom restore the kept sweep and then empty it**, and that is what took
the narrowing snapshot into the session too (`survey_session_keep()` /
`_restore()`), where the order of the forget and the copy is written down and
checked -- and where the restore turned out never to have put the sweep's
*plan* back, so a wide sweep's peaks were being read with a narrow sweep's bin
width.

The survey view also read the site history **off disk on every folded block**,
because the marks were refreshed inside the peak finder and the peak finder
ran during the dwell. The marks come from the history the session holds now,
and the file is read when the site changes or a sweep ends.

**Measuring one candidate has the same settle, and did not.** Selecting a
candidate retunes the receiver, and the blocks already in the pipeline hold
the previous tuning's samples -- so peak power, prominence, bandwidth and duty
were all being computed partly from wherever the receiver had just been. A
spectrum *average* blurs one stale block among the good ones well enough that
it never showed. A carrier measurement cannot: the first live run of
`signal_findings` called the 75.000 MHz clock harmonic "a modulated carrier,
19 dB up" where the same signal recorded and measured offline reads 40.7 dB
and 87% standing still. `survey_measure_settled()` is the rule and
`check-survey-sweep` asserts it.

A sweep also throws away every block that arrives before a step's settle is
over -- it was in the pipeline while the tuner was moving, so it holds the
previous step's samples, and folding it writes that step's signal into this
step's bins. `survey blocks 270 settling 135` says how many; at a 0.10 s settle
and a 0.10 s dwell it is about a third of what arrives.

One record per line, keyword first, integer hertz, the band-plan allocation
last because it is the only field that can contain a space. `candidate` rows
carry the frequency the survey found, the frequency the measurement refined it
to, the width, and any suspicion flags; `survey` rows carry the plan and the
totals.

Built binaries (`./sdrprobe`, `build/`) and `captures/` are gitignored.

## Architecture

### Two bounded contexts, one Viewer

`CONTEXT-MAP.md` splits the domain in two, and the split is load-bearing for
naming: the **Probe** context (`CONTEXT.md`) acquires samples and stops at signal
measurements; the **Decoder** context (`docs/contexts/decoder/CONTEXT.md`) owns
the interpretation of standardized modulation as transmitted information.
Tabs are presentation only, not the boundary (ADR-0010, ADR-0021).

### DSP: generic core + technology modules

- `src/signal_probe.{c,h}` (`signal_`) — what a signal is, for a signal nobody
  has identified. The rule for what belongs here is one line and it is what
  keeps it from becoming a junk drawer: **a measurement belongs in
  `signal_probe` when it needs no sequence.** Oerder-Meyr symbol timing needs
  none, a cyclic-prefix autocorrelation needs none, a Zadoff-Chu correlation
  needs the sequence and stays in `lte_dsp`.
  **`signal_find_carrier()` had a comb of blind frequencies until 2026-09-11**,
  and it is the shape of fault this file keeps warning about: its coarse grid
  stepped `rate/probe * 4`, four times the main lobe of the mix it was
  probing with, so a line one or three lobes off a grid point fell in a null
  at *both* bracketing probes. A **noise-free** tone at 120 010 Hz was lost
  outright, answered 58 kHz away, while the same tone at 120 000 Hz was found
  exactly -- and nothing caught it because every synthetic fixture used
  120 000 Hz, which lands on the grid, and the real captures landed elsewhere.
  The grid is `rate/coarse` now over a `SIGNAL_COARSE_PAIRS` prefix, which is
  both correct and 3.5 times faster; the constant is measured where it breaks
  and the header says how.
  Today: where a carrier is and whether anything rides it
  (`signal_find_carrier`, and the two names are careful -- neither
  `carrier_over_noise_db` nor `carrier_power_fraction` is a term of art, and
  the header says which standard idea each is *not*); the symbol-rate line at
  a given rate (`signal_symbol_line`, which `tetra_symbol_timing` now wraps);
  a burst grid from decided symbols (`signal_repeat_find`, wrapped by
  `tetra_burst_find`); and folding at a period
  (`signal_lag_correlation`, `signal_fold_at`, which `probe-periodicity` now
  calls rather than carrying its own).
  **There is deliberately no blind search for the symbol rate**, and the
  reason is measured: scored against a local floor it finds both TETRA
  captures at 17998 Bd and 37.5 times their floor, and a 25 kHz slice of a GSM
  capture at 28.6 -- where 3466.9 Bd is twice GSM's burst rate. Oerder-Meyr
  detects periodicity in the squared magnitude and a burst grid *is*
  periodicity in the squared magnitude, so asked blind it cannot tell a symbol
  rate from a frame rate. `.scratch/signal-probe/issues/02-*.md` has the table.
  `signal_find_bursts()` is the time-domain half: how long a burst is, how
  often, and what fraction of the look is occupied, at sample resolution
  rather than the survey's 65.5 ms block -- which cannot tell a 120 us
  squitter from a carrier that never stops. Three verdicts, because "nothing
  to report" has two causes: **level** (a carrier, or an empty channel),
  **busy** (a transmitter that has not stopped) and **separable**. Every
  constant in it was measured and three were wrong first: thresholding a
  *raw* envelope reported 134726 bursts in a bare carrier; a 99.9th-percentile
  ceiling could not see Mode S, whose frames are 0.04% of the buffer; and
  contrast cannot separate an LTE downlink's OFDM symbols (191 "bursts",
  20.5 dB) from Mode S (4 bursts, 26.1 dB) -- occupancy does, 0.796 against
  0.0037. Lengths are long by exactly the smoothing window and it is
  subtracted; synthetic bursts of 100, 300 and 1000 us then read exact.
  `signal_envelope_stats()` is the envelope's shape, in the channel mixed to
  zero and filtered to its own width -- **that isolation is the measurement**,
  since across a 2 MHz span the envelope of a narrow signal is the envelope of
  the noise beside it. Read against Rayleigh's 0.5227, which is what complex
  Gaussian noise gives and depends on nothing: FM broadcast reads 0.032, a
  bare carrier 0.137-0.248, TETRA 0.25-0.27, an empty channel 0.545, Mode S
  1.057 and an LTE downlink 1.098. It is a scale and not a classifier -- a
  bare carrier in noise and filtered pi/4-DQPSK read the same number -- and it
  measures the envelope over the *look*: GSM is constant-envelope by
  construction and reads up to 0.79, because it is also TDMA. **The
  instantaneous-frequency histogram that would name FSK is deliberately not
  built**: an empty 25 kHz channel spreads 8.7 kHz against TETRA's 5.0 in the
  same channel, so the noise is wider than the signal and its modes would be
  the noise's.
- `src/signal_frame.{c,h}` (`signal_frame_`) — one sample block, converted
  and measured, and the only owner of what comes out of it: centred I/Q and
  magnitudes, their min/mean/max, the signal statistics, the DC-filtered copy
  the **spectrum** is taken from -- never the samples a decoder reads -- the
  transform, its peak hold, and whether any of it is ready. This was
  `process_block()` in `sdrprobe.c` leaving twenty-odd loose arrays, counters
  and ready flags on `struct app` for every view, session and
  headless path to read directly; `check-sdr-dsp` proved each primitive and
  **nothing proved their composition**, which is where a peak hold survives a
  change of transform size or a decoder is handed filtered samples. It knows
  nothing about what is on screen: the transform size is an argument, because
  `input_scope_owns_spectrum()` is a question about presentation, and a change
  of geometry is *reported* rather than acted on -- the frame drops its own
  peak hold and the Scope drops the waterfall's rows, because those rows are
  not the frame's to clear. `process_block()` survives as the thirty lines of
  application policy that decide the size and act on that report.
- `src/core/signal_findings.h` — one layer over that, and the same relation to it
  that `lte_findings.h` has to the LTE measurements: sentences with their
  numbers attached, and refusals where the measurement cannot reach. It is
  drawn on the survey's candidate panel **above the band plan**, and the
  order is the argument -- a reader who has already read "Aeronautical
  radionavigation -- ILS markers" reads everything after it as detail about a
  beacon, so the measurement has to come first to be believed over the label
  (ADR-0015). On air, 75.0005 MHz reads *a bare carrier, 42 dB over its
  floor; 87% of the channel stands still; nothing rides it* under exactly
  that allocation, and 100.2965 MHz reads *a modulated carrier, 56 dB over
  its floor; almost none of the channel stands still; no symbol rate looked
  for: needs one channel*. **It must not become a verdict**: "18 kBd, 25 kHz
  wide, continuous" lets a reader reach for the TETRA view, and "probably
  TETRA" is a claim nothing here can stand behind.
- `src/sdr_dsp.{c,h}` (`sdr_dsp_`) — technology-independent primitives: byte→float
  I/Q, DC removal, peak binning, signal stats, a hand-written 2048-point
  Hann-windowed FFT → dBFS, power centroid, channel-power reducer, PPM.
- `src/gsm_dsp.{c,h}` (`gsm_`) — GSM 900: ARFCN map, FCCH tone detector, SCH
  decoder (differential GMSK demod → training-sequence sync → rate-1/2 Viterbi →
  parity → BSIC + frame number).
- `src/gsm_bcch.{c,h}` — one layer further, and on the Decoder side of the
  context map: four normal bursts → deinterleave → rate-1/2 soft Viterbi →
  (224,184) Fire code → a System Information message (MCC, MNC, LAC, Cell
  Identity). Fed by `gsm_normal_bursts()` in `gsm_dsp.c`: coherent detection,
  a five-tap channel estimate, residual-offset removal and an equaliser. On
  `testfiles/gsm_arfcn_69.bin` it reports MCC 268 MNC 03, LAC 4010, CI 5131.
- `src/adsb_dsp.{c,h}` (`adsb_`) — Mode S: preamble detect, PPM bit demod, CRC-24,
  DF17/18 field parse, CPR position with an even/odd pairing cache.
- `src/lte_dsp.{c,h}` (`lte_`) — LTE cell search: EARFCN map, PSS correlation
  (Zadoff-Chu, three roots), SSS detection, cyclic-prefix length, frame
  boundary, and a frequency offset measured twice — coarsely from PSS, then
  from the reference signals of slot 1. **It runs at 1.92 MS/s and refuses
  anything else (ADR-0014).** Two traps are worth knowing before touching it:
  the PSS exponent's sign is load-bearing and **negative** -- conjugating a
  Zadoff-Chu sequence of this length swaps roots 29 and 34, a synthetic round
  trip cannot see it, and it has already been flipped once in error to make a
  broken SSS detector agree; and the SSS is detected *differentially*, each
  subcarrier against its neighbour.

  The third and worst trap is the frequency offset. **The PSS measures it as a
  phase, and a phase wraps every subcarrier** -- so what comes back is the
  offset modulo 15 kHz. An uncalibrated dongle is two subcarriers out at
  800 MHz; the PSS still locks at 0.8 with all of that present, while the SSS
  and the reference signals read subcarriers two places from where they should
  and return a confident wrong identity. `lte_cell_search` sweeps integer
  offsets to find the rest, and then re-finds the PSS peak with the offset
  removed, because a frequency error *moves* a Zadoff-Chu correlation as well
  as weakening it.
  **It adds up every half-frame of the block**, not the first alone: where
  cells share a channel a single one is won by whichever is loudest in those
  5 ms, and on EARFCN 6200 that found cell 28 in 370 blocks of 560 where it
  could be read in 541. Adding up needs the crystal's error followed, since 33 ppm
  slides the sequence by a third of a sample in every half-frame. The identity
  has to beat the other 335 by a **factor**, which is stricter the fewer
  symbols were added; a score alone refused real cells among neighbours.
  **The runner-up is not always what it has to beat**: at 2640 MHz PCI 59 and 158
  send one primary sequence at the same instant and each was the other's
  runner-up, and a cell with next to no noise is refused by its own.
  `sss_try()` can take the winner's part out and look at what is left, so one
  root can give two cells.
  Two measurements sit beside the identity rather than after it.
  `lte_reference_power()` is 36.214's RSRP, carrier RSSI and RSRQ over the six
  central resource blocks -- **RSRP in dBFS and not dBm**, so it compares cells
  on this receiver and nowhere else, while RSRQ is a ratio through the same
  chain and transfers anywhere. The reason is **not** the antenna's gain, which
  it was long described as: 36.214 puts RSRP's reference point at the UE's
  antenna connector, so what is missing is an absolute power reference for the
  converter -- dBm at the input per full-scale sample, at a given frequency and
  gain -- which no device here ships with and which is a one-time measurement
  in the same family as the ppm calibration
  (`.scratch/device-model/issues/06-*` and `08-*`). The antenna is a separate
  objection that survives such a calibration: a whip and a handset's internal
  antenna intercept different fractions of one field, so even a correct dBm at
  this connector is not a handset's RSRP.
  `lte_channel_shape()` reports the channel's delay, its spread and the
  frequency drift left after the search's own correction. The delay is the
  phase slope across references scaled by `LTE_FFT_SIZE/6`, which is srsRAN's
  `chest_dl_estimate_correct_sync_error`; the spread is the scatter about it
  with the noise removed using the RS-SINR above, which is why the two were
  built in that order. The trap is the drift: port 0's references appear at
  symbols 0 and 4 **with their shifts swapped**, so comparing reference m
  against reference m compares different frequencies and reads a delay as a
  Doppler -- each is compared against the sum of the two bracketing it
  instead. On air, about two microseconds of spread and a few tens of hertz of
  drift; zero spread on a synthetic buffer built without delay.
  `lte_port_coherence()` says how many antennas the cell is transmitting on,
  from the reference *phases*: a reference symbol has unit magnitude, so
  dividing by the expected sequence leaves the level alone whether the
  sequence was right or not, and only the phase separates a silent port from a
  live one. Eleven differences per port put chance at 0.30. It is what
  identified the band 8 cell as four-port, and it corroborates the count in
  the broadcast's parity mask while sharing no code with it.
- `src/lte_chain_analysis.{c,h}` — the public LTE chain walk, once, for a live
  receiver and for a capture. `lte_cell_search_all`, the primary chosen by
  strongest **correlations**, every other identity's own broadcast channel, the
  primary's channel shape, port coherence and reference power, its Master
  Information Block under the three combining hypotheses, and the run's
  tallies (`lte_confirm`), statistics (`lte_stats`) and repeat rule
  (`lte_mib_repeat_observe`). No `struct app`, no acquisition, no file, no
  stdout, no private `lte_dsp.c` symbol.
  It exists because `--lte-chain` and `probe-lte-chain` implemented the same
  walk twice and drifted twice — the repeated-message rule was written out in
  both, and `lte_cell_search_all` reached a committed capture only after the
  live-only path had become able to return **fewer** cells than the
  single-cell search it generalises. **`probe-lte-chain` still walks its own
  cell from `lte_cell_search`**, deliberately: every white-box diagnostic it
  exists for is measured against that cell, and the two agree on both
  committed captures. `lte_session` is **not** a third adapter and Phase 5 of
  the ticket says why — it latches one cell for a view at 68.3 ms a block,
  where this pays for a multi-cell search and up to three broadcast attempts
  per identity, so sharing would need a mode flag and would put the
  multi-cell cost in the interactive path. **What one cell measures to is
  shared**, in `src/tech/lte_measure.{c,h}`: the level, antennas, channel and
  run statistics. Until 0.95.8 this walk took the plain reference power where
  another cell sends its references on the same elements, and read up to 3.2 dB
  from the view. It allows for that only once it has read the other cell itself.
- `src/lte_mib.{c,h}` — one layer further, Decoder side: 480 soft bits →
  descramble (four offsets, since one transmission does not say which quarter
  of the 40 ms period it is) → rate dematch → tail-biting rate-1/3 Viterbi →
  CRC-16 masked by the antenna-port count → a Master Information Block.
  **A block holds six or seven copies of the message**, and
  `lte_broadcast_read()` adds them up when the first does not read alone. It is
  the one reader for the session and the chain walk.
  `src/tech/lte_gold.h` holds the length-31 Gold sequence both sides need, and
  `src/tech/lte_convolutional.h` the code and parity `lte_control` shares.
- `src/tech/lte_hold.{c,h}` — a carrier's cells from one block to the next. The
  search starts over in every block and passes a crowded cell by in most of
  them. A cell is recalled only when its **own broadcast has been read** and
  `lte_cell_measure_at()` finds it in this block: nothing is reported from
  memory alone, and the measurement alone is not enough, since PCI 398 on
  EARFCN 3475 passes it in every block and has never read. One read is worth
  eight tries at a second, and two that agree are worth 64 without one: a try
  is a broadcast that failed, never a block nobody tried it in. The place comes
  from `acq.raw_first_pair`, which counts dropped blocks and jumps at a retune
  or when the receiver lost samples; `acq.raw_ended_at` is a clock and is not
  good to a sample. The band scan, calibration and a decimated wide capture do
  not use it.
- `src/tech/lte_remove.{c,h}` — a cell whose broadcast has been read, taken out
  of the block, and what is left searched again. It is how the weaker of two
  cells that share a primary sequence **and** their reference positions is
  found: at 2640 MHz PCI 158 was named beside 59 in none of 132 blocks and
  reads in all of them this way. A cell found only there is reported **only if
  it reads**. It doubles a block's search to about 75 ms, more than the 68 a
  block lasts, so nothing does it on every block. The scan's confirmation and
  whose-is-it passes do it in each look, and `lte_session` once in every second
  of signal, which is how the LTE view lists **every cell of the carrier**. The
  cell a reader picks (`lte cell <pci>`, or a row of the scan) is then the only
  one shown, with a stronger one taken out to measure it, and when it is not in
  a block nothing stands in for it. `lte_sib1_find()` does the same on the
  wide grid with the `others` it is told of, their SIB1 included.
- `src/tech/lte_control.{c,h}` and `src/tech/lte_sib1.{c,h}` — System
  Information Block 1 as far as a parity-checked transport block, from one
  sample block at the **whole-cell rate**, 1.92 x 2^n MS/s (ADR-0030).
  `lte_control` is arithmetic and coding with no sample in it: where the
  control channel's elements are, formats 1A and 1C, which blocks they assign.
  `lte_sib1` turns samples into a grid and drives it. **It is told which cell
  it is reading**, because `lte_cell_search()` reports one only when a whole
  subframe 0 is present and an 8.5 ms block often has none.
  **A cell too weak
  to read at once is added up** over its repeats, `struct lte_sib1_combine`,
  placed by `acq.raw_ended_at` because blocks are dropped. **The frequency
  offset comes from this cell's reference signals and never from the cyclic
  prefix**, which is whoever is loudest on the channel: it was 3.3 kHz out
  beside a stronger cell and read as a weak signal.
  `src/tech/lte_sib1_message.{c,h}` is the Decoder side: the block's bits to the
  operators, tracking area code, LTE cell identity and barred status. The
  recorded cell reads MCC 268 MNC 01 and **band 20**, a field that comes after
  all of those and so says the reader never lost its place. **The tracking
  area code and cell identity name a mast and this repository is public**: do
  not commit them. `make probe-lte-sib1` walks a recording and prints them only
  with `SHOW_SIB1=identity`. `src/tech/lte_sib1_session.{c,h}` is the
  machine: once a Master Information Block is believed it asks for the wider
  rate, tries blocks until one reads or 4 s pass, and gives the rate back. It
  answers **per identity**, because one carrier here holds two cells and the
  search alternates between them. It moves nothing itself;
  `src/runtime/lte_sib1_runtime.c` does, on a receiver lease of its own.
  **Anything new that takes the receiver while LTE is up calls
  `lte_sib1_give_back()` first.** On the B210 the whole excursion is about
  70 ms. While it lasts the narrow chain does not run, and
  the LTE view says so. `lte_view_model_build()` shows an answer only while its
  identity **and** its carrier are the ones on screen.
  **It goes on for SIB2, and SIB24 when SIB1 lists it** (`lte_si_find()`):
  whether 5G is offered, and on which frequencies. "Not indicated" is never "no
  5G", which a cell has no way to say. Which subframe they come in is counted in
  samples from the SIB1 that read, a clock kept per cell, and the primary
  sequence only corrects it. At 30.72 MS/s 640 ms is 150 blocks to the sample,
  so a message cut by the end of one is cut every time: `edge` joins two.
  That needs two blocks in a row, so while the rate is borrowed `process_block()`
  takes a spectrum only every 65 ms: one of every block costs more than a block
  lasts.
  **A picture of that view over `lte_b20_wide.bin` or a live cell shows the
  mast**: never commit one. A capture may be at 2, 4, 8 or 16 times 1.92;
  at 16 a block holds less than half a frame, so `lte_narrow_add()` joins them
  for the cell search. An RTL-SDR reads only a six-block cell's.
- `src/tech/lte_turbo.{c,h}` and `src/tech/lte_transport.{c,h}` — the coding of every
  LTE shared channel, which `lte_sib1` is the first to use. The turbo code is rate 1/3 with a quadratic
  permutation polynomial between its two encoders, decoded max-log-MAP;
  `lte_transport` is the layer between that codeword and the air — CRC-24A,
  the filler bits, the 32-column sub-block interleaver and the circular
  buffer. **Both constants transcribed from the standard are checked against
  properties rather than against their own use**: a QPP is a permutation
  exactly when f1 is coprime with K and every prime factor of K divides f2,
  and a CRC register fed its own polynomial must leave no remainder. A wrong
  table that both sides share round-trips perfectly and fails only on air.
- `src/tetra_dsp.{c,h}` (`tetra_`) — TETRA, one 25 kHz carrier down to dibits
  (`.scratch/tetra-network-identity/`). Two things here are unlike everything
  else: **the symbol rate does not divide the sample rate** — 18 000 into
  2 000 000 is 111.11 samples per symbol, where `fm_dsp` gets to pick a whole
  decimation because a station transmits its pilot precisely so a receiver
  needs no blind loop — so the timing is recovered from the symbol-rate line in
  the squared magnitude (Oerder-Meyr), which is the *same statistic* that says
  the carrier is TETRA at all. And **the modulation is differential, so
  absolute phase is irrelevant and a residual frequency offset is still
  fatal**: the four legal phase steps are 90 degrees apart, so a rotation does
  not blur the constellation, it turns every dibit cleanly into a different
  one. It is measured coarse then fine, the fine stage by taking the fourth
  power — every legal step is an odd multiple of pi/4, so four times any of
  them is -1 whatever was sent, and the data cancels itself.
  `lock` is the answer to "is this TETRA": 0.80 on the carrier here against
  under 0.035 for empty spectrum *and* for an FM station.
  `tetra_burst_find()` finds the burst grid **from the symbols alone**, which
  is worth keeping even though the standard is now to hand: it needs nothing
  transcribed, so it works before anybody knows which technology this is. A burst is instead
  recognised by its shape: some positions repeat every period and the rest do
  not. On air it returns 255 symbols — one TETRA timeslot — in every chunk, at
  0.80 against a runner-up of 0.36, with about 180 of the 255 positions fixed;
  empty spectrum and FM return nothing and their best lag wanders. It takes the
  *fundamental*, since anything with a period of 255 repeats as well at 510 and
  1020, and it needs contiguous symbols — a stream stitched from chunks that
  each began at their own timing phase smears every burst position together.
- `src/tetra_sync.{c,h}` — one layer further, Decoder side: 120 scrambled bits
  → descramble → (120,11) de-interleave → depuncture and Viterbi over a
  16-state rate-1/4 mother code punctured to 2/3 → a (76,60) CRC-CCITT → a
  60-bit SYNC PDU. The same chain at different lengths — (140,124) over 144
  type-2 bits, a (216,101) interleaver — reads the broadcast network channel
  out of block 2 of the same burst, which unlike the synchronization block is
  scrambled with the network's **own** extended colour code and so cannot be
  read until the synchronization block has given it up. On `captures/` it reads
  **MCC 268 (Portugal), MNC 3, colour code 17, location area 4375**, with the
  slot, frame and multiframe counters advancing, on **202 of 202**
  synchronization blocks and 190 of 202 broadcast blocks. MCC 268 is what `gsm_bcch` reads from a different technology on a
  different band. Every constant is transcribed from ETSI EN 300 392-2, and the
  scrambler's seed was one slot out at first — the chain round-tripped
  perfectly anyway, because a wrong scrambling sequence is its own inverse just
  as a right one is. **The parity passing on air is the only check that could
  have caught it**, and it is the only one that establishes any of this.
- `src/fm_dsp.{c,h}` (`fm_`) — FM broadcast: discriminator, a coherent 19 kHz
  pilot, and the RDS subcarrier down to soft symbols. **Every rate in the
  multiplex is a whole multiple of the pilot** — the subcarrier is three times
  it and the symbol rate is it over sixteen — so a station transmits the pilot
  precisely to spare a receiver any blind loop, and there is none here.
  Lock is *coherence*, not amplitude: the pilot's size against the multiplex
  ranks a 48 dB station below a 29 dB one, because the loud one has more audio
  in the denominator.
  `fm_audio_decode()` is the sound, in stereo: low-pass, decimate by a whole
  number so no resampler is needed (2 MS/s over 40 is exactly 50 kHz), 50 µs
  de-emphasis — which is Europe, and nothing in the signal says which — and a
  slow level follower. The difference signal rides at 38 kHz with its carrier
  suppressed, and **38 kHz is exactly twice the pilot**, so the same fact that
  hands over the RDS subcarrier hands this over: no loop, no ambiguity. Both
  channels are the sum until the pilot locks. **Play** opens the device on
  first press.
  A resonator sits in front of the pilot loop, and it is load-bearing: the
  correlator sees the whole multiplex, so a stereo station's own 38 kHz
  subcarrier was dragging the loop it is demodulated from. Taking it out moved
  **stereo separation from 23 dB to 65** — the pilot's phase is doubled to
  reach the subcarrier, so noise on it arrives twice as large. `fm_pilot_ppm`
  is the **transmitter's** pilot offset, not this receiver's clock: five
  stations here spread over 59 ppm while each repeated to one, and a pilot is
  only held to ±2 Hz (±105 ppm at 19 kHz).
  The pilot's lock takes **coherence and presence together** — coherence says
  it is a tone, and on a clean signal carrying no pilot at all the loop finds
  a coherent scrap at 19 kHz and reads 0.74; the pilot's size against the
  multiplex says whether it is there. Neither alone is right, and the size
  alone ranks stations backwards.
- `src/tech/fm_scan.h` — walking band II, in two passes and for an arithmetic
  reason: 205 channels on a 100 kHz raster, and deciding whether one carries
  RDS means demodulating it for a quarter of a second, so visiting all of them
  is a minute to find the fifteen that exist. A receiver at 2 MS/s sees
  1.6 MHz at once, so thirteen tunings say where the carriers *are* and only
  those get the quarter second — eleven seconds against sixty. That asymmetry
  is what makes FM the cheap band to scan and does not hold for the cellular
  ones.
  `src/tech/fm_scan_session.{c,h}` is its sequence, shaped as the LTE scan's: it
  says where it wants the receiver and is told whether it got there, and a
  refusal ends it with a sentence. **It ends with its screen**: another view or a
  calibration stops it, where it used to go on retuning under a calibration.
  The FM view decodes baseband in **fixed non-overlapping chunks** and
  accumulates the *bits*, not the baseband: one timing search and one axis
  cost work proportional to their span, so the span stays short, while radio
  text needs twenty-five seconds of groups. A sliding window cannot do it —
  it re-derives its timing offset and drops a leading symbol each pass, so
  which absolute symbol an index means moves underneath you.
- `src/rds.{c,h}` — one layer further, Decoder side: the (26,16) block code,
  the five offset words, groups, and a station's identification, programme
  type and name. **RDS has no preamble**, so synchronisation is a search: a
  syndrome matches by chance about once in two hundred tries, which is why
  four in the offset order is the gate and `rds_sync_odds_per_million()` is
  the number behind it. On `testfiles/fm_rds_tsf.bin` it reads 0x8343, `TSF`,
  news.
- `src/srd_dsp.{c,h}` (`srd_`) — Short Range Device (SRD) 433-435 MHz technology DSP module:
  discovery of transmissions in a whole capture via chunked FFT spectra, carrier refinement,
  envelope extraction, run lengths, chip-period recovery from run lengths --
  by coverage rather than by the first histogram mode, and refusing rather
  than guessing (`SRD_CHIP_COVERAGE_MIN`) -- and
  Manchester decoding (Thomas and IEEE 802.3). Prefix `srd_`. Tests behind `make check-srd-dsp`.
- `src/srd_frame.{c,h}` — the Decoder side of SRD: delimiter discovery (6 runs of 1.5 chips),
  extraction of 80-bit full frames (0x3F header, 64-bit rolling payload, 0xD4 trailer)
  and 24-bit keepalive repeat frames (0x1F header, tag byte, 0xD4 trailer). Tests behind `make check-srd-frame`.
  `srd_device_type_of()` names the device, and **only where the frame proves
  it** — a full or repeat frame has matched a header and a trailer at known
  offsets in a Manchester stream decoded without a violation, which repetition
  cannot manufacture, so it is a keyless-entry remote. Everything a decode
  does not establish reads `unknown`, including every burst with no frame
  whatever its modulation and chip period. This is the line `signal_findings.h`
  draws, standing on stronger evidence: a measurement may not become a verdict,
  and a decode already is one.
  **A waterfall row keeps the frequencies it was measured over**
  (`web/lib/waterfall.js`), so a retune leaves the older rows where they are
  still true and blank where they were not received. A change of sample rate or
  a gap of two seconds starts the history again. That is also why
  `web/wire.js` declines a row stamped with a tuning the page has not been told
  of yet: the first block after a retune is sent just ahead of the state that
  names it, and a kept row would stay wrong.

  **The SRD header has a tuning group** — an arrow either side of a typed
  centre frequency — because the allocation is ten megahertz and a receiver
  hears two, so reaching the far end by panning is a great many presses, and
  until it existed no decode view could say a frequency at all (the Scope's
  centre field is reachable only from the Scope tab). An arrow is
  `srd_tune_step()`: **half a span**, so consecutive tunings overlap by half
  and a transmission on a seam is whole in one of them, and clamped to the
  allocation — the arrows walk the band and the field is what leaves it. Ten
  presses cover 430 to 440.
  **The allocation is 430-440 MHz**, the band plan's own "70 cm amateur / 433
  ISM" row to the hertz. `srd_receiver_ready()` asks whether the receiver is
  *inside* it, not whether the whole of it fits — ten megahertz needs 10 MS/s
  and nothing here samples that fast. It used to demand a tuning within a
  megahertz of 434, which refused eight megahertz of the allocation including
  frequencies this receiver has recorded transmissions on.

A technology DSP module exposes the operations its standard needs and reuses
the generic core where those primitives fit (ADR-0023); modules share dependency
and testability boundaries, not a uniform interface.

Two hard constraints on this layer:
- **No external DSP library** — the FFT and estimators are deliberately
  hand-written and self-contained (ADR-0003). Do not introduce FFTW/liquid-dsp;
  see `docs/liquid-dsp-sdrprobe-assessment.md` for the assessment behind it.
- **The DSP links nothing.** The checks link `-lm` only, no librtlsdr. Anything you add to a `*_dsp.c` must keep that true.

### Presentation: the browser Viewer

- `web/` is the page: `viewer.js` and `wire.js` hold it together, `lib/` the
  shared charts, `views/` one file per tab, `help.js` an entry per control.
  `scripts/embed_web.py` joins it into the binary at build time. The `web-view`
  skill has how to change it.
- `src/model/*_view_model.h` is what a view shows, as plain data and sentences
  included; `src/runtime/*_view_model.c` fills it; `src/server/viewer_message.c`
  spells it and `viewer_link.c` sends it. The page draws it and concludes
  nothing (ADR-0012). **A stream is one row in `viewer_stream.h`**, which says
  its name, its pacing and its type.
- A gesture on the page is a **Viewer command**, parsed in
  `src/server/viewer_command.c` and carried out in `viewer_session.c`, which
  reports what came of it.
- Derived state crosses the link and raw I/Q does not (ADR-0027). What builds a
  view model still has the **raw centred complex I/Q** (ADR-0005).

### Application

`src/runtime/app.h` names what is genuinely shared, and `src/runtime/options.c` parses the
command line. State that belongs to one area lives with it: `struct
acquisition` in `acquisition.h`, and `struct scope_view`, `struct gsm_view`,
`struct calibration`, `struct settings_panel` and `struct adsb_view` in
`app.h`. Reach for `app->cal.*` rather than adding a `calibration_*` field back
to `struct app` — advice `struct app` did not follow until sixteen of them
were counted and moved, which is what the audit in
`.scratch/deepening/issues/06-*` was for: **85 fields when it was counted, 37
now, and the ticket is closed on that number.** Twenty are containers, eight
are genuine handoffs, three are the receiver's applied state (ticket 09,
parked for the second receiver), and six are the process
lifecycle's -- read by one file, which is the deletion test failing in the
harmless direction: a field read once by its *owner* is untidy where one read
once by somebody else is misplaced, and only the second was ever the fault.
**The two largest reductions came from tickets that were not carve-outs at
all** -- `struct signal_frame` took about twenty loose arrays and counters,
`struct receiver_applied` took three -- because they asked what *owns* a field
rather than where it should live. Three earlier moves corrected the field's
*owner* rather than its address, and **the question that found all three is
worth asking of every field before moving it**: `scan_selected_arfcn` was the
GSM view's inspected channel and not the scan's, set by `--arfcn` with no scan
involved; `scan_step_count` was a copy of `bandscan.plan.step_count` that
needed deleting rather than moving; and `settings_error` was also the
acquisition layer's failure line, which is what left `receiver_error` stale on
the very path it had just been created for. If a loop needs something
from an area, give the area an entry point rather than reaching into its
fields. **`struct survey_view` is the
one that has been split rather than merely moved**: what decides lives in
`struct survey_session`. Each area has a `src/runtime/<area>_runtime.c`, with
`runtime.h` declaring what they share; `src/app/app_main.c` opens the source and
picks a loop, `viewer_session.c` or, for a scripted run, `block_loop.c`.

Be clear on what that split is and isn't: every area still reads one big
`struct app`, so this is an organisation of the same coupling, not a set of
modules. Giving each its own state is the change that would make them modules;
`app.h`'s header comment says so.

Its shape:

- **Gain is the profile's, and a list and a range are the same widget.**
  `device_gain_option_count()` / `_value()` / `_format()` turn a tuner's 29
  discrete steps and an AD9361's continuous range into one stepper, because
  that is what a panel shows either way. **`GAIN_UNIT_INDEX` exists because an
  AD9361's receive gain is a gain-table index** that UHD advertises as
  `0..76` and looks like dB -- what a step is worth depends on which of three
  band tables is loaded, chosen at 1300 and 4000 MHz -- so the panel writes
  `index 40` rather than a decibel it did not measure.
- **A retune is a transaction, and it is checked.**
  `src/receiver_runtime.{c,h}` owns the sequence every screen's retune goes
  through -- stop, apply, flush, read back, restart -- and the rollback at
  each step, and `check-receiver-runtime` drives all of it against a fake
  device and a fake worker. **Not one of those branches had ever executed
  under a check**: they took `struct app`, they lived beside `main()`, and the
  receiver path is the half no check reaches (ADR-0012). The case that matters
  is the rate taking and the tuning then refusing, where a refusal has to put
  the *rate* back too or the receiver is left sampling at a rate nothing asked
  for. Phase 1a of that ticket also measured something worth knowing: **the
  RTL-SDR backend does not refuse an unreachable setting** -- 10 Hz and a rate
  inside librtlsdr's own hole both return success and read back -- so
  "Receiver rejected ..." is a message for a failure this device does not
  produce from an out-of-range value, and nothing notices a tuning the tuner
  could not honour.
- **Why a retune failed has its own name.** `retune_receiver()` is the retune
  every screen uses, and all five of its failure messages used to be written
  into `calibration_status` and prefixed "Calibration" -- so a survey step
  that would not tune reported its reason on Calibration's status
  line, on a screen nobody was on, about something that was not calibration.
  The LTE view read that buffer by hand to find out why 1.92 MS/s had been
  refused, which is the tell. It is `app->receiver_error` now: one writer,
  and whichever screen asked is the reader. Two calibration paths had been
  *depending* on the shared buffer -- returning -1 with no status and letting
  the headless report print whatever the retune had left there -- and quote it
  deliberately now. **The acquisition lifecycle was the other half of the same
  buffer**, writing into `settings_error` instead: `start_acquisition()` and
  `stop_acquisition()` are what `retune_receiver()` calls, so fixing only the
  retune left `receiver_error` stale on exactly the path it was made for. Both
  halves report there now, and the one path that returned -1 with no message
  at all -- `acquisition_attach_source()` -- is why the headless line had an
  `"unknown"` fallback.
- **The receiver is behind a seam.** `src/runtime/device_backend.h` is a vtable --
  open, close, tune, rate, ppm, gain, flush, stream, stop -- and
  `<rtl-sdr.h>` is included by **exactly one file**, `backend_rtlsdr.c`.
  `struct app` carries a `struct device_session`, not an `rtlsdr_dev_t *`.
  There are two implementations plus a capture (`backend_capture.c`, which is
  mostly refusals because a recording holds one tuning at one rate with one
  gain baked in), and `check-device-backend` adds a fake and a
  nothing-implemented backend so the failure and NULL paths are reachable
  without hardware. `flush` is an entry rather than a detail:
  `rtlsdr_reset_buffer()` had thirteen call sites and a backend with no
  pipeline returns 0, which is truthful and lets every caller keep one
  retune-then-flush path. **UHD is optional** -- `HAVE_UHD` defaults to 0
  because the adapter is unwritten, and `device_backend_uhd()` returns NULL in
  a build without it, so callers ask rather than testing a macro.
- **Threading** lives in `src/runtime/acquisition.c`, which owns `struct acquisition`
  and does not include `app.h`. A worker (`receiver_worker` for the librtlsdr
  async callback, `file_worker` for the paced file pacer) hands 256 KiB blocks
  to the render thread through a **single mutex-guarded, overwriteable slot** —
  `struct latest_block`, consumed by `consume_latest`. Not a queue: a slow
  renderer drops blocks rather than lagging (ADR-0002). Headless *file*
  playback is the one exception: `acquisition_set_lossless()` makes the file
  worker wait for the consumer instead of overwriting, and stop pacing to real
  time, so a scripted decode sees every block and gives the same answer twice.
  Never set it for a receiver — blocking the librtlsdr callback loses samples
  for real. SIGINT/SIGTERM are
  blocked around `pthread_create` so only the main thread handles them.
  The device handle, playback file and sample rate are *borrowed*: call
  `acquisition_attach_source()` before starting a worker, or it reads a NULL
  capture and segfaults — the fields exist and zero-initialise, so the
  compiler will not tell you.
- **The serve loop advances each block through `frame_advance()`**, and runs
  one decoder, the open tab's: `enum active_tab` with `enum decode_kind`, which
  a Viewer sets by opening one. It goes on running with Settings over it, and
  after the browser has gone. What a view asks of the loop, a spectrum only now
  and then, goes with the rate it borrowed (`decode_view_pace()`): a calibration
  over it that measures a signal is at another and needs every block. A subscription
  decides what is *sent*, not what is computed; the Scope's own path runs on
  every block (`.scratch/web-visualization/issues/09-*`). Don't add a mode
  flag; extend those enums (ADR-0008). What a decode view does when shown, left
  and up, and how its walk ends, is its row in `src/runtime/decode_view.c`.

`--survey-save` writes a scripted sweep to `surveys/` and folds it into the
site's history, which is what the page's Save button does.

Walking the LTE chain over a live cell, which `probe-lte-chain` only does for
a capture:

```sh
./sdrprobe headless --lte-chain --earfcn 6200 --lte-chain-seconds 30
./sdrprobe headless --lte-chain --lte-chain-band 20       # scan, walk the best
```

Four lines per block -- PSS, SSS, power, MIB -- a `neighbour` line for any
other cell on the carrier, then a funnel and **one verdict per identity**.

The verdict is the part that matters, and it is not a count. A carrier holds
more than one cell -- EARFCN 3625 here holds two -- but the multi-cell search
also mistakes sidelobes for cells, and it makes the same mistake every block,
so a false identity repeats as faithfully as a true one. On that carrier PCI
410 was reported 59 times in 364 blocks and never decoded anything, while
PCI 190 was reported 104 times and read 16 messages. Any threshold on
sightings would have confirmed the wrong one. `src/tech/lte_confirm.h` asks instead
whether the identity's *own* broadcast channel decoded -- scrambled with the
identity, checked by a CRC, and so not something repetition can manufacture --
and reports `confirmed`, `unread` or `spurious`. Three verdicts, because "seen
often and never read" is its own answer and a weak real cell lands there too.

**The antenna-port coherence gate that suppresses those false identities is a
gate on the *neighbours*, not on the cell the carrier is about**, and it was
applied to both until 2026-09-09. `lte_cell_search` admits the strongest
root's cell on the primary and secondary sequences, asking for coherence only
where the second is in doubt, and every other caller takes that answer, so gating it again here
made `lte_cell_search_all` able to report **fewer** cells than the path it
generalises: `lte_b8_pci330_4port.bin` came back empty on 1 of its 6 blocks
where the single-cell search returns cell 330, because two co-channel cells
depress each other's reference coherence under 0.55 and both were dropped.
`check-lte-dsp` pins the invariant on both real captures now -- whatever the
single-cell search finds, the multi-cell search finds too -- and on air the
second cell of EARFCN 3625 went from 57 decoded broadcast messages in 45 s to
186, still `confirmed`. Nothing was loosened for it: the constant is
untouched and the neighbours still have to earn their place. The `power`
line is 36.214's reference-signal measurements over the six central resource
blocks: `rsrp_dbfs`, `rssi_dbfs` and `rsrq_db`. **RSRP is dBFS and not dBm**,
because nothing here knows the antenna's gain or the cable's loss, so it
compares cells on this receiver at this gain and nowhere else; RSRQ is a ratio
of two powers through the same chain, so every fixed gain cancels and it is
directly comparable with a handset's. `check-lte-dsp` pins exactly that by
doubling a buffer and asserting RSRP moves 6.02 dB while RSRQ does not move at
all. It is also what tells two cells on one channel apart: EARFCN 3625 here
carries PCI 190 at -33.3 dBFS and PCI 402 at -35.0. Which stage stops is
the diagnosis: no PSS is tuning or band, PSS without SSS was the conjugated
sequence, SSS without parity is the broadcast channel, and parity without a
repeat is chance. A live cell gave 175 blocks, 169 cells, 168 messages.

Calibrating from a script, which is how the gate is reachable at all
(ADR-0012):

```sh
./sdrprobe headless --calibrate gsm --arfcn 113
./sdrprobe headless --calibrate lte --earfcn 6200
./sdrprobe headless --calibrate lte --calibrate-band 20     # scan, take the best
./sdrprobe headless --calibrate gps                         # B210, GPS with a fix
```

One `cal-measure` line per residual and a `calibrate-result` at the end saying
whether it locked and, if not, which clause of the gate was still unsatisfied.
Every measurement rather than a summary, because the verdict is one bit and the
sequence is what shows whether the scatter is the estimator or the crystal.

Over the air, calibration takes two references. GSM measures an FCCH tone; LTE takes the
offset `lte_cell_search` already measures -- coarsely from the primary
sequence, then the whole subcarriers by search, which is the half that matters
because an uncalibrated dongle is two subcarriers out at 800 MHz. Both feed the
same gate, LTE through a source of its own, `CALIBRATION_SOURCE_LTE`, and the source rule
matters more with three than with two: residuals from different references have
different centres and a buffer holding both passes the gate while suggesting a
correction belonging to neither. An LTE calibration borrows 1.92 MS/s
(ADR-0014) and gives the rate back on close. Measured on air, the two agree to
about a ppm -- GSM ARFCN 113 gave -31.3 and LTE EARFCN 6200 gave -32.5.

**A GPS's pulse is a fourth source and measures something else**
(`src/runtime/gps_reference.h`): the crystal itself, timed on the device's own
clock, where the others measure what the correction in force leaves over. So
`gps_reference_residual()` takes the correction off first, or every lock would
suggest correcting again. Only with a fix, and only on the `gpsdo` time source:
on `internal` the device makes a pulse of its own, which reads perfect and
means nothing. Minutes apart on the B210 it read -3.638 ppm where GSM ARFCN 9
and LTE EARFCN 6300 read 3.64 and 3.63 of residual. It tunes nothing, so it
borrows nothing, and Auto does not use it.

**A correction is held to a hundredth of a ppm** (`src/core/ppm.h`), 9.5 Hz at
950 MHz, and every one measured, typed or read from a file goes through
`ppm_step()` because "did it change" is asked with `==`. Print it with `%g`,
never `%d`: a double through `%d` is garbage, and the two variadic writers that
hid that carry the format attribute now. In whole ppm the B210 kept 0.36 ppm of
error, 340 Hz at 950 MHz. With -3.64 applied GSM ARFCN 9 read -0.01 of residual
and LTE EARFCN 6300 read 0.00. In the config a fraction is a line of its
own, `calibration_fine`, **before** the whole-number one: an older build moves
lines it does not know to the end, so hundredths it left behind are told apart.

**The pulse then watches the correction in force**, whoever measured it
(`update_pulse_drift()`). Each look at the clock, every five seconds, gives one
reading of the crystal; the median of the last minute against the correction is
the health dot. It retunes nothing, so it is not opt-in, and while it answers
the GSM re-check stays away.

**The GPS tab is an overlay** (`src/runtime/gps_runtime.c`), as Settings is, and
stops nothing: what was running goes on under it. It is there only for a
receiver that has a GPS, so no capture shows it, and `scripts/gps_planted.mjs`
puts made-up readings in the page for `check-web-layout` and
`make screens NAMES=gps`. **The receiver position is in one stream,
`gps_position`**, which a page is sent only while it shows it, and in no log,
report or other message (ADR-0033): `check-viewer-message` looks for its digits
in all of them. **A picture with the position shown is never committed.** Which
second a pulse began comes from a sentence sent later, and one second out looks
steady, so `gps_clock_offset()` refuses a sentence of a doubtful age.

**Auto calibration finds its own reference.** `startup_session.{c,h}` is the
machine, behind the Calibration tab's **Auto** button and `--calibrate auto`:
it scans GSM 900 with `gsm_scan_session`'s walk, takes `scan_select_bcch()`, and
falls through to an LTE band scan when nothing carried a broadcast carrier. It
is named for the form that used to ask, at startup, where the receiver was;
the form went with the window (ADR-0024, ADR-0029).

**The tab's Start is that machine too**, on the channel it names and with
`keep_measuring` set, so it goes on past the lock until it is stopped, and after
a correction is applied. **Every GSM walk is `src/tech/gsm_scan_session.{c,h}`**:
Auto's, the tab's Scan and the GSM view's. A step the receiver refuses is passed
over and counted. There were two of each until 0.94.4, and the page's was the
one no check ran.

**GSM leads, and not because it is more precise.** Both references pass
through the same gate at the same tolerance, and the on-air pair above agree
to about a ppm. It leads because **only an FCCH-backed calibration enables the
drift re-check** -- `update_drift_check()` returns immediately unless
`cal.gsm_valid`, which only `CALIBRATION_SOURCE_FCCH` sets -- because an FCCH
is a tone where a PSS phase wraps every 15 kHz, and because a GSM reference
costs **sixteen steps of 0.8 s** against minutes for a band of LTE channels.
The fall-through is on **"no BCCH"**, never "no power": `scan_choose()` sits
beside `scan_select_bcch()` and falls back to the loudest channel, which for a
band full of carriers that are not GSM hands the calibration one with no tone
in it.

**The band it falls to is the LTE tab's**, 20 unless another was picked. It was
the lowest in reach, 28, which has no LTE here: 179 s and no cell, where band 20
locks in 16. A refused tuning moves the GSM scan on and ends the LTE one with
the reason. `startup_obey()` is the one place either loop tunes for it: while
each did its own, a refusal's next step was thrown away and the search hung.

**A tone that follows the receiver is not a signal.** The SCH gate proves a
base station is transmitting on the channel; it does not prove the line the
detector locked onto is that station's FCCH, since the search is +/-50 kHz and
returns the strongest thing inside it. So the receiver is moved
`STARTUP_TONE_SHIFT_HZ` and the line asked again -- a real one has an absolute
frequency and cannot follow the tuning. Measured: two real lines repeated to
**0.07 and 0.28 ppm**, while ARFCN 17's moved **3.5 ppm** and was not an FCCH,
so `STARTUP_TONE_REPEAT_PPM` sits at the geometric middle of that gap rather
than on either edge.

**The receiver is consistent, and that was worth measuring rather than
assuming.** One transmitter recorded from five tunings across 400 kHz repeats
to **272 Hz**, with 71 Hz between two recordings at one tuning. An earlier
-1.8 ppm-per-MHz "trend" across three channels was an artefact of the sweep
that found it -- `.scratch/startup-installation/issues/09-*` has both.

**The tone is found, judged and read in its own channel, and it was not.**
`gsm_fcch_detect()` took a lag-1 angle over the whole 2 MHz, which is the
power-weighted mean frequency of everything in it. Until 0.70.1 that was the
answer, kilohertz out and by a different amount at every tuning; it is why
ticket 09 called ARFCN 63 12 ppm low, which is withdrawn. Until 0.94.2 it still
chose the *moment*: when traffic channels stronger than the tone averaged out
near it, that passed for the tone, and ARFCN 9 read +71 ppm or nothing,
depending on the traffic. **It "found" a tone on ARFCN 8, which has none, in up to 114
of 123 blocks.** The channel is filtered out first now, and the confidence is how
much of it is one line: over 0.96 at a tone here, mostly under 0.5 in traffic and noise,
0.72 at most.
It hears weaker tones than it did, so a GSM scan marks more
channels, and with an RTL-SDR that can be a harmonic of its own
(`.scratch/startup-installation/issues/10-*`).

**Two references, or none.** A search asks the band what to calibrate
against, so it owes a second opinion: after one channel locks the gate the
machine measures the next-best verified carrier and requires the two within
`STARTUP_AGREE_PPM`. Disagreement is a **refusal** that applies nothing and
reports both numbers -- `app.h` said so before it was built, and
`.scratch/startup-installation/issues/08-*` is why it had to be. Three channels here gave **+71, +51 and +35 ppm** through the unfiltered estimate above, and *no single-channel
statistic separates them*: the spreads overlap, and the worst offender decodes 284 synchronisation bursts
in 25 s. A caller that **names** the channel is not second-guessed --
`--calibrate gsm --arfcn N` is an instruction, not a question.
**Only the browser's Auto button asks for that second opinion.** Commit f7ba192
(2026-09-15) turned it off for `--calibrate auto`, which
locks on the first carrier that passes the gate; `startup_begin(app, 1)` turns
it on.

`make probe-fcch` is what settled the shape of it: it sweeps `gsm_fcch_detect`
across a channel with a narrow search at each step, where the shipping
detector takes one winner over +/-50 kHz. Each channel
shows one clean peak, so the detector was not preferring a wrong line; it was
misreading the right one. Since 0.94.2 only the tone itself is reported, where the
confidence used to read 0.96 to 0.997 at *every* position in an occupied carrier.
**Pass `RATE_FCCH`**: an empty `make` variable
vanishes from the argument list rather than becoming an empty argument, so
omitting it shifts every positional after it. And **`STEP_FCCH` and
`HALF_FCCH` are separate knobs on purpose** -- they were one, so resolving a
few-kHz effect meant stepping in a few-kHz stride and the answer came out
quantised to the size of the thing being measured.

**No `probe-*` or `bench-*` target was built by `make check`, and four of them
had stopped compiling** -- and then three again, when `src/` grew folders,
which is why `check-probe-sources` compiles every C file in `scripts/` now. It
checks syntax, not linking and not output. `device_profile_rtlsdr()` gained a
tuner argument and every *test* was updated because tests are in `CHECK_UNITS`;
`gsm_chain_probe`, `adsb_chain_probe`, `dsp_bench` and `survey_threshold_probe`
were not, and it was found only by reaching for one mid-diagnosis. Same shape
as `check-signal-probe` existing and never being gated.

**A probe that stops compiling is the benign case.** Every diagnostic that
takes a capture opens it through `scripts/probe_capture.h`, which asks the
sidecar for the container; until 2026-12-28 they all assumed 8-bit, and a
16-bit capture came back as twice as much noise under a confident report. Both
reporters carried their own byte-to-float conversion until
`.scratch/srd-434-decode/issues/05-*` put them through `sdr_dsp_convert_iq()`,
and getting that seam wrong twice produced no error at all -- it produced
**confident empty reports**, which is the worst failure available to a tool
whose job is to say whether a band is empty. `sdr_dsp_convert_iq()` **requires
`magnitude_out`** and returns 0 pairs for a NULL rather than skipping the work,
so `probe-ook` announced "no transmission anywhere in this capture" about a
capture holding four; and `sdr_dsp_spectrum()` takes a **`full_scale`** that
was left at `1.0f` while the samples moved to counts, putting every bin 42 dB
high until peak and median met, which prints the same sentence for an unrelated
reason. What caught both was diffing the *whole* report across the change and
requiring it to be identical -- every statistic in these tools is a ratio, so
the one line that legitimately moved (a peak, now labelled in counts) moved by
exactly 127.5. Do that on any change to a diagnostic's loader; there is no
check that will.

**A tone is not a broadcast carrier, and the scan takes the loudest.**
`GSM_FCCH_SEARCH_HALF_HZ` is 50 kHz, so the detector reports any coherent line
within that of where an FCCH would be -- so the chosen channel has to produce
a **parity-valid synchronisation burst** before anything is measured against
it, and a candidate that cannot is dropped in favour of the next best.
`.scratch/startup-installation/issues/08-*` recorded ARFCN 63 passing that
gate and still reading 14 ppm from ARFCN 113, a constant 13 kHz bias on one
channel's tone; the unfiltered estimate explains it. **Auto still
files nothing without a click**, and it shows the channel, the BSIC and the
correction so the click is an informed one.

**`--calibrate auto` and the Auto button are one machine**, and folding the
two found a shipped bug that
no check could: the headless path called `update_calibration_measurement()`
**every loop iteration** rather than once per block, recording each block's
residual five to twenty times. The ring is 64 deep and the gate reads a median
and a MAD over it, so duplicates defeat the exact thing those statistics are
for -- two of three live runs locked on a run of outliers and suggested a
correction 45 ppm wrong. `check-startup-session`
pins one-residual-per-block.

The verdict then lives in the **health indicator**, hovering a dot for the
correction, the reference and how long ago. Nothing here dismisses itself on a
timer: a correction is a standing fact about the receiver, and a surface that
erased itself could not answer "what am I corrected by?" a minute later.

**The environment answers for a launcher that cannot reach the command line**
-- `SDRPROBE_SITE`, `SDRPROBE_ANTENNA`, `SDRPROBE_RECEIVER_LABEL`,
`SDRPROBE_NO_BROWSER` -- read through a lookup passed to
`options_apply_environment()` rather than `getenv()` inside the parser, because
that is the one thing a check cannot control. **A flag beats a variable beats
the config file**, and an empty variable is not a value: a unit file that forgot
to fill one in must not file every sweep under the last site used.

**What the log records.** `loop` says when a pass of the serve loop outlasts
a block and which part did (`src/server/loop_watch.h`), at most once in ten
seconds, and sums each screen up when it is left. It is what to read before
guessing where a stall is. It also has
`cal`, `startup`, `gsm-scan`, `lte-scan`, `config` and `installation`
keywords, using **the same field names `--calibrate` prints** (`observed_ppm`,
`sem_ppm`, `source`, and the reason vocabulary), because two
vocabularies for one measurement is how a grep stops working at the seam. The
`open` line carries the version; a second `installation` line carries the
receiver, site, antenna and gain, and has to be second because the serial is
not known until the device is open. And `retune_receiver()`'s comment promised
that "a retune that fails is exactly the one worth having a record of" while
logging only the request -- the outcome is logged now, quoting
`receiver_error`.

- **A scripted run is a step and a report over `block_loop()`**
  (`src/runtime/block_loop.h`), which takes the block, processes it and knows
  when to stop. Do not write another loop. One rule for a receiver that fails, or
  refuses a tuning the run cannot go on without: report what there is, say why
  once on stderr, exit 1. Getting to the end and finding nothing is 0.

- **Borrowing the receiver says when it may not be moved.** `receiver_borrow()`
  takes a function that answers that, or NULL for an owner with nothing to cut
  in two. The drift re-check asks every claim and has no list of scans, so a new
  scan under a view's claim goes in that view's answer.
  An owner that tunes with `receiver_tune_held()` or `receiver_walk()` can then
  ask `receiver_moved()`.

- **A walk moves the receiver with `receiver_walk()`**, which says when the
  tuner arrived, and a settle is timed from that and not from before the move.
  Every `now` is `monotonic_seconds()`, the serve loop's too; only what the page
  is sent counts from the start of the session. The 5G scan is the one that tunes
  with `receiver_tune_held()`: it wants an exact rate and has no settle, since it
  drops what the ring held.

- **Calibration lock** (`calibration_gate.h`, fed by `startup_session`)
  gates on a median/MAD-based standard error over a *source-homogeneous* residual
  buffer — mixing centroid and FCCH residuals is the bug the gate exists to
  prevent (ADR-0004). Do not soften the gate without reading it.

## Versioning

`src/runtime/version.h` holds three numbers; the page's corner and `--version` are
both built from them, so they cannot disagree. **Semantic Versioning 2.0.0,
read against the command line, the headless reports and the file formats --
not against the screens** (ADR-0016). A moved panel is MINOR; a decode
corrected to read a field it previously got wrong is PATCH, because the wrong
answer was never the contract.

Bumping it is editing three numbers in that header. Nothing derives it from
git: a build from a dirty tree would claim to be a tag it is not.

**And every `check-*` rule belongs in `CHECK_UNITS`.** `check-signal-probe`
did not, so the suite existed, passed, was picked up by `check-touched` --
which reads the rules rather than the list -- and was never run by the gate or
by the pre-push hook. The two failure modes are the same shape and neither is
visible from a green run: the audit is one line and belongs beside the header
one.

```sh
for r in $(grep -oE '^check-[a-z0-9-]+:' Makefile | tr -d ':' | sort -u); do \
    case "$r" in check|check-dsp|check-touched|check-pipelines) continue;; esac; \
    grep -q "$r\b" <(sed -n '/^CHECK_UNITS=/,/^$/p' Makefile) || echo "NOT GATED: $r"; \
done
```

**Every header the program includes belongs in `CORE_HDR`**, and nine once did
not. The audit
is one line and worth re-running after adding a header:

```sh
for h in $(ls src/*/*.h | xargs -n1 basename); do \
    grep -qE "SRC\)/[a-z]+/$h" Makefile || echo "MISSING: $h"; done
```

**That audit broke silently when `src/` grew folders**, and it is the exact
fault it exists to catch. It grepped `$(SRC)/<file>`; the paths became
`$(SRC)/<layer>/<file>`, so it matched nothing and reported **104 of 104
headers missing** -- loudly, as it happens, but a pattern that matched
*everything* instead would have reported none and been believed.
`check-layers` is the gated version of the same idea and needs no pattern:
it reads the folders.

A header listed only by its own `check-*` rule rebuilds the check when it is
edited and not the binary, and `make check` cannot catch it, because the checks
have their own dependency lists and are perfectly up to date.

`version.h` is in `CORE_HDR` so that editing it rebuilds. It was not, for a
while, and the failure is quiet in the worst way: the header says one version,
`make` reports nothing to do, and the binary keeps claiming the last one it was
built with. The corner and `--version` still agree with each other -- they
share the header -- which is exactly what makes it hard to notice.

## Conventions

- C, `-Wall -W` clean, 4-space indent, 80-ish column wrap, `/* ... */` comments.
  Prefixes are namespaces: `sdr_dsp_`, `gsm_`, `adsb_`, `signal_`.
- **A frequency is a `hertz`** (`src/core/hertz.h`), 64 bits, printed with
  `PRIhertz` and made from a double with `hertz_of()`. In 32 it ends at 4295 MHz,
  and past that it wraps and tunes somewhere else with no error. A sample rate
  is a `uint32_t`. librtlsdr takes 32 bits, and its backend refuses more.
- Functions return `0`/negative for success/failure and print to `stderr`;
  `struct app` is threaded through explicitly, no globals beyond the signal flag.
- Signal conventions match dump1090 and are not free parameters: unsigned 8-bit
  interleaved I/Q with 127.5 = zero, 2 MS/s (1 sample = 0.5 µs), block size
  `16*16384`.
- Test captures are `testfiles/<tech>_<detail>.bin`, each with a `.json`
  sidecar. `lte_b20_wide.bin` is a whole 10 MHz cell at **15.36 MS/s**, 16-bit,
  204.8 ms, and must read MCC 268 MNC 01 and band 20. **It is the only check
  that catches a misplaced control channel**: the unit suites write their
  subframe with the reader's own layout, and with the acknowledgement
  channel's spacing wrong they stay green while this reads nothing. Its sidecar
  holds the three numbers that name the mast; `check-pipelines` compares them
  and prints none of them. `lte_b20_pci28.bin` is at **1.92 MS/s**, not the house rate, and
  must keep reading **cell 28** under the normal cyclic prefix in **all 30 of
  its blocks** — that identity is the check a conjugated PSS cannot pass. It was
  29 until 2026-12-29, with block 25 reading a primary sequence at 0.80 and no
  secondary one, because the search looked at one half-frame of the thirteen.
  `lte_b7_wide_sib24.bin` is 102.4 ms of a 20 MHz cell at **30.72 MS/s** and
  2660 MHz. It must say 5G is offered and name 3620.64 and 783.75 MHz, from a
  SIB24 that is cut by the end of a block. A picture over it names a mast.
  `lte_b7_two_cells.bin` is 2640 MHz, where 59 and 158 share a primary sequence:
  59 must be named and read in all 22 blocks, and 158 in some by the plain
  search and in all 22 by `lte_cells_read()`.
  `lte_b8_three_cells.bin` is a carrier
  where cells 330, 394 and 395 share a frame boundary; 330 must be
  named in all 16 and read in at least 14, which takes adding the copies up.
  `adsb_cpr_pair.bin` is the only one recorded by the app itself
  (`"provenance": "recorded by sdrprobe"`, 29.7 dB, R820T); it must keep
  decoding 6 frames with 1 global CPR position resolved, which is what makes it
  worth keeping — it is the only capture that exercises the even/odd pairing
  cache end to end. `adsb_modes1.bin` is denser but its provenance is unknown. The three GSM captures must
  keep decoding their own BSIC in `check-gsm-dsp` — 59 (NCC 7 / BCC 3) for
  `gsm_arfcn_69.bin`, 56 (NCC 7 / BCC 0) for `gsm_arfcn_73.bin`, 38 (NCC 4 /
  BCC 6) for `gsm_arfcn_113.bin` — with frame
  numbers that increase and track the burst timeline. The three BCCs are the
  point of having three: the BCC picks the training sequence every normal
  burst is found by, so hardcoding one passes ARFCN 69 and fails 113.
  `tetra_cc17.bin` and `tetra_cc32.bin` are a pair and the pair is the point:
  colour code 17 against 32, location area 4375 against 4658. The broadcast
  channel is scrambled with the network's **own** colour code, read out of the
  synchronization block first, so a decoder that hardcoded one would read one
  capture and fail the other — the same argument that gives the GSM set three
  captures for three BCCs. Half a second each at 2 MS/s, which is ample because
  this base station sends a synchronization burst in every timeslot, about
  seventy a second. `tetra_cc32.bin` is tuned to 392.8735 rather than a round
  number: recorded at 392.84 the carrier was 33.5 kHz away, the coarse
  estimator pinned at the edge of its range and half the blocks failed — and
  since TETRA channels are 25 kHz apart, a search wide enough to cover that is
  wide enough to select the neighbour.
  `nr_n78_three_cells.bin` is 0.36 s of 5G at 15.36 MS/s, tuned to 3619 MHz.
  It must keep reading cells **190, 191 and 402** at 3620.64 MHz, one on each
  primary sequence, and all three broadcasts with `offset 4`, `control 12` and
  `search 5`. The unit suites plant their cells with the reader's own sequences
  and tables, so this is what says they are 5G's.
  `nr_n28_no_sib1.bin` is 0.36 s at **7.68 MS/s** and 760.95 MHz: cell 930 must
  say it has no SIB1, and 144 and 146 that they are barred and have one. It is
  at the search's own rate, too narrow for SIB1.
  `nr_n78_weak_cell.bin` is 0.4 s at 3729 MHz whose first look finds cell **652**
  and does not read it: it must read when asked again, and must say `unasked`
  rather than vanish when the capture is cut to one look.
  `nr_n78_control.bin` is 80 ms at **30.72 MS/s** and 3619 MHz in which cells
  190, 191 and 402 say how SIB1 is sent, seven messages in all. `check-nr-sib1`
  holds the frame, slot and blocks of each cell's strongest, and that its SIB1
  says MCC 268 MNC 03 and band 78. This and the next are the only checks there
  that the reader's tables did not also write.
  `nr_n28_control.bin` is the same at 783.75 MHz with everything at 15 kHz:
  cells **190** and **191** must say MCC 268 MNC 03 and band 28.
  `nr_n28_loud_symbol.bin` is the same at 760.95 MHz: cell **144** must say
  MCC 268 MNC 06, and names no band, from a message with one of its two symbols
  drowned, and cell **146** the same once 144's is taken out.
  `nr_n28_passed_by.bin` is the same again, where the search alone does not name
  **146**: it must be found beside 144 and say 268-06.
  `nr_n78_repeats.bin` is the same length and rate at 3727.2 MHz: cells **703**
  and **981** must say 268-06, which takes adding their transmissions up.
  `carrier_75000_bare.bin` is not a technology and that is the point: 2 s of
  the 75.0005 MHz clock artifact -- the first member of a 75 MHz x 2^n family
  clocked with this receiver, recorded here as 25 MHz x 3 until 175 and 225
  were measured absent (`.scratch/device-model/issues/10-*`) -- which the band
  plan calls an
  ILS marker beacon and which carries nothing. Recorded **300 kHz below it**,
  so the carrier lands at +300 kHz and clear of the receiver's own DC offset;
  `signal_find_carrier()` guards a band around zero and would otherwise find
  the DC spike. It must keep reading a bare carrier at about 47 dB over its
  floor with about 0.92 of the channel standing still, and no burst structure.
  It is the only real-signal check `signal_probe` has -- everything else there
  is synthetic, and a synthetic signal agrees with whatever assumption built
  it. Windowed on 140-210 kHz it returns a real neighbour at +176 kHz at
  38 dB, which is what makes the search window the caller's responsibility
  rather than a default. **Searched across the whole span it returns the
  target**, because that is the strongest line there; it used to return the
  neighbour, and that was the coarse scan's blind comb rather than a fact
  about the capture -- see `SIGNAL_COARSE_PAIRS`.
  `fm_rds_tsf.bin` is at **2.048 MS/s**, tuned to 89.5 where TSF is, and
  three seconds long. It must keep reading identification 0x8343 and the name
  `TSF`; the name alone would pass with the differential sense backwards, so
  `check-pipelines` asserts the programme type as well, which lives in a
  different block of every group -- and the tuning, because the capture it
  replaced was tuned 89.6 against a station at 89.5 and nothing said so.
  **Three seconds rather than two is margin, not generosity**: a name is four
  segments seen whole twice and agreeing, one second of this capture names
  nothing, and two seconds names it only depending on where the segment cycle
  falls -- a separate two-second recording of the same station minutes earlier
  did not. The old capture was on the lucky side of that.
  `gsm_arfcn_9_beside_traffic.bin` is 1 s from the B210, 16-bit, at 936.4 MHz:
  ARFCN 3, 5, 7, 9 and 11 must show a tone at 0 ppm, and 4, 6, 8 and 10, which are traffic
  up to 15 dB stronger, none.
  `gsm_arfcn_113.bin` is the only one of those three whose cell is on air **at the site
  these are worked on**. 69 and 73 were recorded elsewhere and their cells are
  not audible here, so they cannot be re-recorded from this desk — which is a
  fact about where the receiver is, not about the network. This file said they
  "went off the air with the operator's refarming"; **there is no GSM
  refarming here and that claim was never measured**, it was inferred from two
  captures going quiet after the receiver moved. ADR-0022 is the same
  observation made properly: a signal that vanishes when the installation
  changes has not gone off the air, and a history that could not tell those
  apart would report it as though it had. Those real-signal
  invariants are the only checks a wrong SCH field layout cannot satisfy: the
  synthetic round trip passes against any layout the encoder shares.
- **`testfiles/srd_remote_control_ook_a.bin` and
  `srd_remote_control_fsk.bin` are external fixtures.** Their names and
  sidecars describe the SRD protocol and receiving setup. Missing captures are
  reported as skips.
- **`check-pipelines` and the SRD unit suites exercise them when present.** Every
  capture-driven group in `tests/pipelines.sh` is guarded by `have`, which
  reports a missing capture as a skip rather than silently omitting coverage.
  The OOK group requires the band survey to place the transmitter near
  434.417 MHz and the assembled decoder to recover full frames. `make
  probe-ook` reaches the same carrier by a route sharing no code with the
  survey.

## Working in this repo

- **When the context has grown long, assess the skills before continuing.** A
  long session is the only time there is evidence to assess them with: by then
  it is on record which skill was reached for, which was ignored, and what had
  to be worked out from scratch anyway. Three questions, each answered by a
  change to `.claude/skills/` rather than a note: **did a skill earn its
  place** -- one that was loaded and not followed, or whose advice had to be
  worked around, costs context on every invocation and is trusted, so improve
  it or delete it; **was the same script written more than once** -- a scratch
  harness written three times is a tool, and belongs in `scripts/` behind a
  `make` target where the numbers land in a ticket instead of a transcript,
  the test being repetition rather than usefulness; and **was something
  learned that no skill knows** -- the failures worth writing down are the
  ones where the arithmetic was right and the claim was false, and the skill
  that should have prevented it is the one to amend. **Say what changed**: a
  skill is instructions that will be followed without being re-read, so a
  silent edit to one silently changes how this repository is worked on. Name
  the skill, the change, and the part of the session that was the evidence.
  `AGENTS.md` has the long form.
- **Vocabulary is enforced by `CONTEXT.md`.** Each term lists an _Avoid_ line
  (e.g. the scatter view is never a "constellation" in Probe language, "sample
  block" is never a "packet"). Use the glossary's term in code, comments, UI text,
  and commit messages; flag a genuine gap rather than inventing a synonym.
- **Decisions live in `docs/adr/`.** Read the ADRs touching your area first. If a
  change contradicts one, say so explicitly ("Contradicts ADR-0007, but worth
  reopening because…") instead of silently overriding it.
- **Issues are local markdown** under `.scratch/<feature-slug>/`: `spec.md` plus
  one file per ticket at `issues/NN-<slug>.md`, with a `Status:` line
  (`needs-triage` / `needs-info` / `ready-for-agent` / `ready-for-human` /
  `wontfix` / `resolved`) and conversation appended under `## Comments`. See
  `docs/agents/issue-tracker.md`.
- Deep-dive references: `docs/ARCHITECTURE.md` (this program's layers and state),
  `docs/dump1090-reference.md` (dump1090 internals — that source is *not* in
  this repo), `docs/srd-remote-control-ook-capture-and-decode.md` (a 434 MHz SRD remote control
  captured and characterised end to end, and the three fixed windows that made
  `probe-signal` call a capture of it empty),
  `docs/cellular-frequency-correction.md`,
  `docs/sch-frame-number-decode.md`, `docs/sdrprobe-implementation.md`.
