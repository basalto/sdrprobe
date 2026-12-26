# Band surveys

One JSON per sweep, kept so they can be compared. The data lives in
`surveys/`, which is **gitignored**: a sweep measures one location with one
antenna, the same kind of thing as `captures/`, and it is nobody else's
baseline. This file is the format; the sweeps are yours.

A single survey says what is transmitting; a series says what changed, which is
the more useful question and the only one that needs the files to accumulate.

## From the survey window

The survey is where the application opens, and **Survey** is a top-level tab
beside Scope and Decode. It is not a fifth numbered Scope view: the four Scope
views draw whatever the receiver is pointed at, while Survey walks the receiver
across a band (ADR-0020).

The view carries the same thing as the command line: a **site** and an
**antenna** field on the row under the range, and a **Save survey** button. The
fields start from the saved configuration and write straight back to it, so
naming the site here is the same act as `--site` and lasts as long.

Save refuses while the site is empty and puts the cursor in the field, rather
than writing a sweep labelled nothing. It writes the same JSON the script
ingests, so a sweep saved from the window and one piped from a headless run are
interchangeable, and one reporting tool reads both.

The site and the antenna are both **combos**: type a new one, or pick one this
receiver has used before. Picking beats retyping, because spelling one place --
or one antenna -- two ways makes it two of them, and nothing downstream can
tell. The antenna defaults to `telescopic`, which is what a dongle ships with,
and that name is in the list from the start so the picker is never empty.

**The tuning correction is kept per receiver and site**, and shown beside each
name in the list. It compensates one receiver's crystal, but is measured
against whatever reference the site offers and it drifts -- so neither another
receiver at the same place nor the same receiver carried elsewhere inherits
it. Picking a site applies the correction recorded for that receiver there,
and `Apply PPM` in the calibration overlay records a new one against both.
`--ppm` still wins for one run, until the site is changed;
`--claim-calibration` is the explicit act that stores it. Unclaimed, it is the
correction in force and never the crystal's error, which stays whatever was
measured here. Survey history is narrower still: receiver, site, and antenna,
because changing the antenna changes what can be heard (ADR-0018, ADR-0022).

## Maxima and signals

A peak finder returns local maxima and a transmission has more than one, so the
raw candidate list counts shoulders as stations. Every sweep is therefore also
grouped into **carriers**, and everything above the measurement -- what is new,
what is missing, what to ask again about, what to remember -- works on those.

Two maxima are one signal when nothing separates them: the power between them
never drops far below the lower of the two. A trough is what a band edge looks
like. Each carrier's extent runs out to the trough on either side, which is
also what makes a *weak* peak's width mean anything -- marking where it falls
20 dB below itself does not, since one already near the floor never gets there
and its extent runs to the end of the band.

A carrier reports two centres. `centre_hz` is the middle of its extent and is
what identifies it; `power_centre_hz` is where the energy actually sits. They
differ for a lopsided signal: a loaded LTE downlink measured on air had its
power a megahertz above its middle, and a history matching on that would call
the same carrier new every sweep.

The candidate list shows each maximum with the **width** and **shape** of the
signal it belongs to, and what this site has heard of it: `new`, `steady`,
`on/off` for something that comes and goes, `by hour` when the coming and going
follows the clock, or `gone`. The shape is a
description of the measurement -- `tone`, `narrow`, `medium`, `wide`, `very
wide` -- and never an identification; read it against the allocation, which is
the other half. Medium inside the FM allocation is a station; medium inside a
gap in the table is worth a closer look.

`report` says how many signals a sweep's candidates grouped into, and the
headless sweep prints a `carrier` line per signal alongside the `candidate`
lines -- the candidates are what was measured, the carriers what it was
concluded to mean.

## Watching

**Watch** sweeps, folds what it found into what the site knows, says what
changed, and sweeps again. From a script, `--survey-watch <n>` does the same
for a fixed number of sweeps and prints a line each:

```
watch sweep 3 carriers 10 appeared 0 quiet 1
watch-summary sweeps 6 appeared 16 quiet 13
```

The folding is the point. A watch that only looked would learn nothing --
every sweep would call the same signals new, because "new" means this site has
not heard it and nothing would ever have been written down.

It needs a site, and refuses without one: there would be nowhere to put what it
learns.

**It is also the only way a daily pattern becomes visible.** The history keeps,
per signal, how many of the site's sweeps in each hour of the day heard it --
against how many sweeps that hour has had. Counting sweeps alone cannot tell
"alternates minute to minute" from "runs from six until midnight", because both
are heard in half of them. So a signal whose presence follows the clock is
reported as **`by hour`** rather than `on/off`, which is the difference between
a transmitter worth investigating and an office that closes.

That classification is demanding on purpose: four distinct hours each swept at
least three times, and sixty percentage points between the busiest hour and the
quietest. Intermittent is the honest answer while the pattern is unknown, and
a daily rhythm claimed from two sightings would be reading tea leaves.

## Asking again about what changed

A sweep step is about a tenth of a second: enough to notice a carrier, not
enough to be sure of one. So the marks below are claims, and over three hundred
steps some will be wrong -- a transmitter between bursts reads as missing, a
moment of noise reads as new.

**Ask again** revisits each of them. It tunes to the frequency, takes six
looks, **measures each on its own block**, and counts. A handful of targets
takes seconds against a sweep that ran for minutes, which is the same bargain
the LTE band scan's confirmation pass makes and for the same reason: a wide
search has to be generous, so something narrower must have the last word.

The count is what makes six looks worth more than one, and it gives three
answers rather than two:

| looks it was up in | verdict |
| --- | --- |
| all of them | `confirmed` |
| some of them | `intermittent` |
| none | `refuted` |

**Intermittent is a finding, not a failure**, and it is most of what the
mobile-satellite bands are. One pass over 1600-1670 MHz put four of seven
signals there -- at one, two, three and three looks of six -- and with two
verdicts every one of them was `refuted`. That mattered beyond the label: a
refuted "new" is never written to the history, so the next sweep called it new
again and the next pass refuted it again, and those allocations could never
become known however many sweeps heard them.

The level reported is the **best single look**, not an average and not a
peak-held spectrum. Holding was tried first: it raises the noise floor along
with the signal, so a burst present in two looks of six came back at 4.7 dB --
under the 6 dB bar it had cleared twice -- and the number contradicted the
verdict beside it.

What it finds goes into the history, rather than what the sweep guessed. A
"new" signal that does not hold up is never remembered -- once it is in, the
next sweep calls it missing and the noise becomes a permanent ghost.

From a script, `--survey-confirm` runs it as soon as a sweep finishes, and
prints the verdicts:

```
# confirm <frequency_hz> <claim> <verdict> <prominence_db> <hits>/<looks> <bandwidth_hz> <flags|-> <measured_hz|0>
confirm 94728027 new refuted 2.9 0/6 1953 unresolved 94563477
confirm 95706500 missing refuted 47.8 6/6 33203 - 95706812
confirm 129605469 new confirmed 23.1 6/6 6836 reference,clocked-here 129604689
confirm-summary asked 11 confirmed 8 intermittent 1 refuted 2
```

The count is how many of the looks it was up in and how many there were; the
width and the flags after it are what the closer look measured, which the
sweep could not supply -- at 212 kHz a bin cannot resolve a 25 kHz carrier,
and the comb test refuses to run at all when the bin is that wide.

**Two frequencies, and they are not the same number.** The first keys the row
and matches the `candidate` rows above it: it is what the sweep asked about.
The last is where the pass actually found the carrier, and it is **the
frequency the flags are about** -- the pass retunes to the target, searches
around it, and reports where the energy was. One live row read
`confirm 135833252 ... reference,unresolved,clocked-here 136005118`: three
flags true of 136.005 printed beside 135.833, 172 kHz away. Only the first was
printed until 2026-09-11, so that row asserted three things of a frequency
none of them could be true of
(`.scratch/reading-origin/issues/03-*`).

The gap is worth reading on its own. On a **refuted** row it runs to 150-200
kHz, which is the carrier search wandering to the edge of its window with
nothing to lock to -- the same signature `testfiles/carrier_75000_bare.json`
describes for an empty frequency. On a confirmed row it should be small, and a
large one means either a lopsided carrier or the search finding a stronger
neighbour; nothing here tells those apart yet, and printing both is what makes
the question askable.

**Both callers print that record through one function.** The window's pass and
the headless sweep's each had their own `printf` loop, and the two had already
drifted: the headless header line promised five fields where its rows carried
seven, and the window printed no `kind` line at all. One spelling, or a saved
survey and a screen come to disagree about the same signal.

The second line is why the pass exists at all -- the sweep called that
frequency missing and a proper look found it 47.8 dB above the floor -- and
the third is why it needed a third answer.

**The window and a script ask about different things, deliberately.** The
window has a site history to lean on, so it revisits only what changed -- what
this site has never heard, and what it has heard and did not this time. A
headless sweep may be the first this site has ever taken, and its output *is*
the report, so `headless --survey ... --survey-confirm` revisits **every
signal the sweep found**, strongest first, up to twenty-four.

That is what tells a standing transmitter from a moment of noise, and above
1.5 GHz the difference is most of the list. One 1400-1766 MHz sweep found ten
signals and the pass confirmed **one**; the same flag over band II confirmed
all twenty-four broadcast stations. Refuted entries are still reported and
still written down -- the verdict goes beside the signal, never in place of it
(ADR-0015).

### A prominence and nothing else

Some frequencies clear the pass's bar and are still empty. Five in one
290-310 MHz sweep were confirmed **six looks out of six** while reading no
standing carrier, under one per cent of the channel standing still, and an
envelope variation of 0.520 to 0.539 -- against Rayleigh's **0.5227**, which
is the coefficient of variation of a complex Gaussian's magnitude and depends
on nothing at all. Five independent frequencies landing there to two decimals
are five measurements of noise.

A prominence bar is cleared by noise structure every time it is offered, so
counting looks cannot separate them and more looks cannot help. Two
independent statistics can, and the pass has both, so those frequencies are
flagged `no-carrier` and **kept out of the site history whatever their
verdict** -- otherwise they are remembered for ever and reported "gone"
whenever a later sweep fails to find the same noise.

They are marked `~` in the candidate list and counted separately in its
header, beside the `*` that means the receiver's own comb. The two are
different findings and a reader acts differently on each: `*` means unplug the
antenna and sweep again, `~` means the frequency is empty however often it was
seen.

**What the flag claims is "indistinguishable from noise", not "is noise".** A
real spread signal buried at its own noise floor reads the same, and nothing
here can tell those apart -- which is why the words on screen say what was
measured (ADR-0015).

### What kind of thing it was

The pass has the receiver settled on one frequency for six blocks, which is
more than the window's own measurement gets, so it also measures what
`signal_probe` can say about *kind* -- and prints it on its own line:

```
kind 89503418 a modulated carrier 52.9 0.003 0.064 level 0.0000
kind 93696777 a modulated carrier 46.2 0.515 0.426 level 0.0000
kind 75000488 a bare carrier 41.9 0.871 0.019 level 0.0000
```

After the frequency: the carrier verdict, how far its line stands over the
floor beside it, what fraction of the channel stands still, how much the
envelope varies (Rayleigh's 0.52 being what noise reads, and -1 meaning the
measurement refused), whether the envelope is separable into bursts or busy or
a level, and the fraction of the look occupied.

The second and third lines are the point of having it. Both are strong,
confirmed, continuous carriers and the `confirm` line says almost the same
thing about each; one is a broadcast station carrying a programme and one is a
clock harmonic with nothing on it, and only the standing fraction tells them
apart.

**The shares in those three example lines predate the statistic becoming a
mean over segments** and are left as they were recorded rather than
re-invented: `carrier_power_fraction` was measured over the whole look, so a
drifting carrier cancelled against itself, and it is a mean over segments of
`SIGNAL_STANDING_SEGMENT_BLOCKS` now (`.scratch/standing-fraction-drifts/`).
Every reading moved **up** -- a modulated signal is partly coherent inside one
segment -- and the modulated ones moved most: measured on the corpus over one
sample block, FM went 0.007 to 0.190 and TETRA 0.013 to 0.108, while the bare
75.0005 MHz carrier went 0.888 to 0.905. No verdict in the corpus changed.

A line appears only for a target the pass actually caught. A target it never
caught has no kind, and printing zeros for one would be worse than silence:
zero is not what a heavily modulated signal reads -- those read a few
hundredths to a fifth -- and a burst count of zero means "continuous".

**The pass tunes 300 kHz below each target rather than onto it**, because the
carrier search guards a band around zero so it cannot lock onto the receiver's
own DC offset -- tuned onto the target, it would skip the signal it was
pointed at. That costs about 2 dB of prominence, measured: the same 75.0005
MHz carrier recorded at both tunings reads 21.9 dB tuned onto it and 20.1
tuned below.

## What the site remembers

Saving a sweep also folds it into
`surveys/history-<receiver>-<site>-<antenna>.txt` -- the whole receiving setup,
ADR-0022, because a change of antenna is not a change on air -- a small
line-oriented summary of everything that setup has ever heard: each frequency,
the level it was last heard at, how many sweeps it has appeared in, and which
sweep it last appeared in. The JSON files are the archive; this is what the
window reads, and it is deliberately simple enough to edit or delete by hand --
delete it and it rebuilds from the next sweep you save.

With a history the survey window annotates the sweep in front of you:

- a **green tick** under a candidate this site has never heard before;
- a **hollow mark** where something it has heard is absent this time, drawn
  only inside the range the sweep actually covered -- a sweep of one band says
  nothing about a signal three hundred megahertz away;
- a **popup** under the cursor giving the frequency, the level, the allocation,
  and what the site remembers: *new here*, or *heard in 3 of 5 sweeps*, or
  *last 2 sweeps ago at -41.3 dBFS*.

Both marks are drawn under the trace rather than over it. A survey is a
measurement and the memory is an interpretation of it, and the two should not
be easy to confuse.

**Matching happens at the coarser of the two resolutions.** A sweep of the
whole tuner places a station to within 200 kHz; a sweep of one band places it
to 2. Comparing the fine sweep against the coarse memory at the fine tolerance
calls the same station new *and* the old entry missing at once, which is
exactly what the first live run did. Each entry therefore records the bin width
that placed it, and the better placement wins when they merge.

## Recording one from a script

```sh
./sdrprobe headless --survey --survey-range 24M:1766M --survey-dwell 0.12 \
    --survey-save
```

`--survey-save` does what the window's Save button does -- writes the JSON and
folds the sweep into what the site has heard -- and prints where it went:

```
survey-saved surveys/2026-09-03-165948-88M-108M.json candidates 30 carriers 29
survey-history site site-a sweeps 2 signals 32 new 6 quiet 3
```

It refuses without a site, for the same reason the button does. Piping through
`ingest` still works and is the way to attach a `--note`.

## Recording one by hand

```sh
./sdrprobe headless --survey --survey-range 24M:1766M --survey-dwell 0.12 \
    | ./scripts/survey_tool.py ingest --note "where the antenna was, and why"
```

The note is the part a later reader cannot recover. Levels are only comparable
between sweeps taken the same way, so record the antenna, the gain if it was
set, and anything unusual about the location -- a survey with no note is a
number nobody can use as a baseline.

24-1766 MHz is what an R820T reaches, and at 0.12 s a step it takes about four
minutes.

**24-1766 MHz is one receiver's reach, not the program's.** It comes from
`device_profile.tune_lower_hz` / `tune_upper_hz` (`src/core/device_profile.h`), and
`survey_bands.h` filters the band plan by it -- so the **Band...** picker
offers 54 allocations on an R820T and 60 on a 70 MHz - 6 GHz part, and neither
list contains the other. A wideband device opens 2.4 GHz ISM, 5G n78 and the
5 GHz RLAN bands, and **loses** everything below about 70 MHz: short wave, CB,
the 6 m and 10 m amateur bands, band I television. The 25 MHz clock
fundamental goes with them; its third harmonic at 75.0005 MHz, which
`testfiles/carrier_75000_bare.bin` holds, stays reachable.

Under file playback the picker offers **one** allocation -- the one the capture
sits in -- and that is deliberate rather than broken. A capture is at one place
on the band and cannot be moved, so its profile's tuning range is that single
frequency (`.scratch/device-model/issues/02-*`). A sweep needs a live receiver
and the view says so.

Files are named for the second they were taken, `2026-09-03-051319-24M-1766M
.json`, and neither writer will ever put one over another: if the name is
taken it picks the next free one. Sweeps are minutes of somebody's time and
there is no getting one back. The date alone was not enough -- four full
sweeps in one day once left a single file.

## Reading them

```sh
./scripts/survey_tool.py report surveys/<one>.json
./scripts/survey_tool.py diff  surveys/<older>.json surveys/<newer>.json
```

`report` groups by the band plan's own name for each frequency, which is what
turns a list of 247 candidates into a finding. `diff` compares only where the
two sweeps overlap, and says what appeared, what went, and what moved by 8 dB
or more.

**`diff` refuses two sweeps from different sites.** They are not a before and
an after; comparing them reports the move as though the band had changed, which
is the one way this archive can mislead rather than merely disappoint. Pass
`--force` if you have a reason. It also warns when two sweeps share a site
label but their fingerprints do not -- one of them was probably taken somewhere
else -- and when the antenna differs.

The `rf-environment` skill in `.claude/skills/` is the analysis layer over
these: what is known, what is new, and what is worth measuring next.

## What is in a file

`schema`, `recorded_at`, `range_hz`, `sweep` (steps, bins, dwell, blocks,
settling), `receiver` (tuner, antenna, gain_db), `site` (label, fingerprint),
`totals`, `confirmation` (asked, confirmed, intermittent, refuted, and
`targets` -- one per frequency the pass revisited, with `hz`, `claim`,
`verdict`, `prominence_db`, `hits`, `looks`, `width_hz` and `flags`),
`candidates` -- each with
`hz`, `dbfs`, `prominence_db`, `centre_hz`, `width_hz`, `extent_hz`,
`resolved`, `flags`, `confirmed`
and `allocation` -- and `carriers`, each with `centre_hz`, `power_centre_hz`,
`lower_hz`, `upper_hz`, `width_hz`, `dbfs`, `prominence_db`, `maxima`,
`confirmed`, `allocation`, and -- where the confirmation pass caught the
signal -- `kind`: `carrier` (its verdict in words), `over_noise_db`,
`standing_share`, `envelope` (Rayleigh's 0.52 being what noise reads, and -1
where the measurement refused), `bursts` and `occupancy`.

`kind` is on the carrier rather than in the confirmation block because the
carrier is what `diff` compares and what the history remembers, and it is
**absent rather than zeroed** when the pass never caught the signal: a
standing share of 0.000 is lower than anything the statistic reports for a
real modulated signal, and a burst count of zero reads as "continuous", so a
zero would be a claim rather than a gap.

**Both writers produce the same shape.** The window and `--survey-save` write
through `survey_store.c`; a script writes through `survey_tool.py ingest`; and
the two used to differ -- the C side alone recorded `confirmed` on each
candidate and carrier, the script alone recorded `extent_hz`, `resolved` and
the `targets` array. That was not academic: `report` reads `resolved`, so of a
file written by the window it said the sweep "predates the extent being
recorded", which blamed the sweep for the writer's omission about a sweep
taken that morning. The only field one has and the other cannot is `note`,
which is an argument to `ingest` and has no equivalent when a window saves.

`report` calls out any carrier with nothing riding it, and `diff` reports a
**change of kind** on its own line. That is the comparison this archive exists
for and it is invisible in every other number: a carrier that was bare in one
sweep and modulated in the next has the same frequency, much the same level
and much the same width.

Two conventions worth knowing before comparing anything:

- **Flagged candidates are kept, never dropped.** A `flags` entry means the
  survey thinks the candidate resembles the receiver rather than the band -- a
  reference comb, a DC offset at a step centre. The comb is spaced **1.6 MHz**,
  which is 28.8/18: every ninth tone is also a multiple of 14.4 MHz, which is
  all the survey used to know about. Two things have to agree before the finer
  comb is claimed, because 1.6 MHz is sixteen times the 100 kHz broadcast
  raster and one FM channel in sixteen sits on it: the sweep must be able to
  place the candidate to a fortieth of the spacing, which a sweep wider than
  about 650 MHz cannot, and the candidate must be a bare tone at that sweep's
  own resolution. 94.4 MHz, the loudest station at this site, is on the comb
  and 27 survey bins wide, and is not flagged. The survey does not remove
  them and neither does this, because removing a peak would hide a real
  transmitter that happens to sit on a harmonic (ADR-0015). `report` and `diff`
  set them aside and count them; they stay in the file.
- **`confirmed` says whether anybody went back and looked**, and its four
  values are four different facts: `confirmed` means it was there every time
  the pass looked, `intermittent` that it was there some of the times,
  `refuted` that it was not there at all, and `unconfirmed` that no pass asked
  about this frequency. Writing the last two the same way is what leaves a reader unable
  to tell a signal that failed a second look from one nobody checked. A
  candidate takes the verdict of the carrier it is a maximum of, since that is
  what the pass tuned to.
- **`settling` counts the blocks a sweep threw away** after each retune,
  because they were captured while the tuner was still moving. It is not
  waste: folding them writes the previous step's signal into this step's bins.
  At a 0.10 s settle and a 0.10 s dwell it is about a third of what arrives.
- **`allocation` is a lookup, not an identification.** It says which
  allocation the frequency falls in, and nothing about what is actually
  transmitting there. Band 28 in the 2026-09-02 sweep is labelled "LTE band 28
  downlink" and is carrying 5G NR.

## Compare like with like

`diff` warns when two sweeps used a different dwell or gain, because it cannot
tell sensitivity from change. A longer dwell finds weaker peaks, so diffing a
0.12 s sweep against a 0.25 s one over the same band reports most of the
difference between the *sweeps* as though it were a difference in the air. Use
the same parameters for anything meant as a baseline.

## Absence is weak evidence

A 0.12 s dwell catches a bursty transmitter about as often as it misses it, so
one sweep finding nothing at a frequency means little. Two sweeps agreeing
means considerably more. This is the same rule the LTE band scan had to learn
the hard way -- see `LTE_SCAN_MIN_LOOKS` in `src/tech/lte_scan.h`.
