---
name: rf-environment
description: Say what is on air here, what changed since the last sweep, and what is worth decoding next, from the accumulated surveys in surveys/. Use when asked about the RF environment, after recording a survey, or when choosing the next technology to work on.
---

# Reading the environment

`surveys/` holds one JSON per sweep so they can be compared. A single survey
says what is transmitting; a series says what changed, which is the question
worth asking.

## Steps

1. **Report the newest survey.**

   ```sh
   ./scripts/survey_tool.py report surveys/<newest>.json
   ```

   It groups candidates by the band plan's name for each frequency, which is
   what turns a list of 247 peaks into a finding. Candidates flagged as
   resembling the receiver are set aside and counted, never dropped.

2. **Diff against the one before**, if there is one.

   ```sh
   ./scripts/survey_tool.py diff surveys/<older>.json surveys/<newer>.json
   ```

   Only where the two overlap in frequency. Read "gone" with suspicion: a
   0.12 s dwell catches a bursty transmitter about as often as it misses it, so
   an absence in one sweep is weak and an absence in two is worth something.

3. **Find out what is already settled** before treating anything as new. Each
   `.scratch/<effort>/spec.md` says what it covers and whether it closed;
   `TODO.md`'s Implemented section is the shortest orientation. Reopening a
   closed question is the expensive mistake here, and the closed ones are
   closed for reasons that have not changed.

4. **Put any candidate for new work through both gates below** before
   proposing it. Both, every time, and in this order.

5. **Recommend with the measurement attached.** "FM is strongest and carries
   RDS, pilot 32 dB over noise and the 57 kHz band 10 dB over it" is a
   recommendation. "FM is a good next step" is a guess wearing its clothes.

## Two gates, and why they exist

Both were learned by getting it wrong, one of them at the cost of a ticket and
an afternoon.

### Does it fit the receiver?

An RTL-SDR manages about **2.4 MS/s** before it drops samples, 3.2 at its
limit. Work out the bandwidth of the thing that must be captured *whole* --
not the channel, the specific signal a decoder has to see in one piece -- and
compare.

5G NR on n28 failed here, and only after a ticket had been written for it. Its
synchronisation signals are 127 subcarriers, which is 1.905 MHz at 15 kHz
spacing and fits, but 3.81 MHz at 30 kHz and does not. A correlation over a
recording said 30, and that was wrong: six cells there read at 15 on a B210
(2026-12-31). It still fails, because the broadcast is 240 subcarriers and
3.6 MHz wide at 15 kHz. `.scratch/nr-cell-search/` has the whole of it.

DVB-T fails the same gate at 8 MHz, permanently.

### Is it actually there?

**An allocation is a lookup, not an identification** (ADR-0015). The survey
prints the allocation a frequency falls in and can say nothing about what
occupies it -- band 28 is labelled an LTE downlink and carries 5G NR.

So measure before believing the label:

```sh
make probe-periodicity FILE_PERIODICITY=captures/x.bin
```

Two lag correlations, no sequence model, immune to the tuning error: a burst
folded over its own period says LTE (every 5 ms) or NR (every 20, and nothing
at 5), and the cyclic prefix names 15 or 30 kHz spacing. For a technology with
a different frame period, fold at that period instead -- what matters is a
peak far above its own floor at a phase that holds.

DAB+ failed this gate. Band III has 17 candidates, 1.536 MHz fits comfortably,
and the OFDM machinery would have carried over almost whole -- it was the
obvious recommendation. Folding at DAB's 96 ms frame, where the phase
reference symbol must repeat identically, gives 1.4 times its floor. There is
no DAB here.

For something without a burst structure, measure the payload directly: RDS was
confirmed by finding the 19 kHz pilot and the 57 kHz band above the noise. Note
that both the stereo and RDS subcarriers are *suppressed*, so a measurement at
the exact frequency finds nothing by design -- integrate a band either side,
against a band of the same width where nothing should be. Getting that wrong
the first time reported no RDS on a station that plainly has it.

## Then judge it as work

Once both gates pass, rank on what the repository actually gets:

- **A message, not a waveform.** The technologies here end in something the
  transmitter is *saying* -- MCC/MNC/LAC/CI, a Master Information Block, an
  aircraft position. Something that demodulates to audio is a demodulator, and
  sits oddly beside the rest.
- **Reuse.** An OFDM technology inherits the FFT, the resource grid and the
  Viterbi; a burst technology inherits the correlator. Reuse is worth real
  weight, but never enough to survive a failed gate -- DAB had the best reuse
  of anything considered and is not there.
- **Whether it is reachable from where the work happens.** Two of the three
  GSM captures cannot be retaken at the desk they are used from: those cells
  were recorded at another site and are not audible here. It is worth being
  precise about which of the two this is -- a transmitter that stopped, or a
  receiver that moved -- because only the first is a fact about the air, and
  guessing the first when it was the second is how "the operator refarmed the
  band" got written down here as though somebody had measured it.
- **Whether it is anyone's to decode.** TETRA is present and its
  synchronisation burst is close kin to GSM's SCH, so it would reuse a great
  deal. It is emergency-services spectrum, and the question of what may be
  decoded from it deserves an answer before code rather than after.

## Recording another sweep

```sh
./sdrprobe headless --survey --survey-range 24M:1766M --survey-dwell 0.12 \
    | ./scripts/survey_tool.py ingest --note "antenna, gain, where, why"
```

About four minutes. The note is the part a later reader cannot recover, and
levels only compare between sweeps taken the same way. `docs/band-surveys.md`
has the file format.

The survey view saves too -- a site combo, an antenna field and a **Save
survey** button, writing the same JSON -- so a sweep somebody ran by eye is not
lost when the program stops. It also keeps a per-site memory and annotates the
next sweep against it: a tick under what this site has never heard, a hollow
mark where something it knows is absent, and the history under the cursor. That
answers "what is new here" at a glance, which is the same question `diff`
answers between two saved sweeps.

**Watch, when the question is what changes rather than what is there.** `Watch`
on the Survey tab, or `--survey-watch <n>` from a script, sweeps repeatedly and
folds each sweep into the site's history, reporting what appeared and what went
quiet. Left running it is the only thing that answers "does this come on in the
evenings" -- the history counts presence per hour of the day, and a signal whose
absence follows the clock is reported `by hour` rather than `on/off`.

**Do not report those marks as findings.** A sweep step is a tenth of a second,
enough to notice a carrier and not enough to be sure of one. `Ask again` on the
Survey tab, or `--survey-confirm` on a `--survey-range` run, revisits each claim
with six blocks on the frequency and prints a verdict. It routinely overturns
them: a sweep that called a station missing has been shown one 47.8 dB above
its floor. Confirm before telling anyone the band changed.

The antenna and site come from the saved configuration rather than the command
line, so they are right by default; `--antenna` and `--site` change them and
the change sticks. `diff` refuses two sweeps from different sites outright.
