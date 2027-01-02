# 07 - Frequencies above 4295 MHz

Status: resolved

Independent of the WiFi tickets before it.

A frequency is a `uint32_t` of hertz, which ends at 4294967295. A B210 reaches
6 GHz, and its profile and the band picker say so, so **the survey offers bands
that `parse_frequency()` then refuses**. That is a fault today, WiFi or not.

## What to do

- Widen it everywhere: 59 files under `src/` declare one. **A missed one wraps
  and tunes somewhere else with no error**, so turn on `-Wconversion` for the
  work and read what it says about frequencies.
- One type with a name, rather than `uint64_t` at each place, so a miss can be
  searched for.
- The binary messages with a range in their header carry two 32-bit frequencies
  (`viewer_message.c`, `web/wire.js`, `scripts/viewer_client.py`). Page and
  program ship together, so the layout can change in one step.
- `printf` formats, the config, capture sidecars, survey JSON, site history.
- librtlsdr takes 32 bits: its backend refuses what does not fit.
- Sample rates stay as they are.

## Checks

- 5240 MHz through each way in: the command line, the survey's fields, a
  command from a page, the config, a sidecar, a saved survey.
- The fake backend is asked for exactly the frequency that was typed.
- Every allocation the picker offers can be typed back.
- Live: a sweep of 5150 to 5350 MHz. What no check sees is a retune that wraps.

## Comments

**2027-01-02.** `hertz`, in `src/core/hertz.h`, 64 bits.

- `-Wconversion` named every place that still narrowed: after the change none is
  left in `src/`. An explicit cast is silent, so those were read one by one.
- The two frequencies in a ranged message's header are 64 bits each, so its
  arrays start at 36.
- Every allocation a 70 MHz to 6 GHz receiver is offered can be typed back and
  swept, in `check-survey-handoff`.
- Live, 5150 to 5350 MHz in 13 steps: each was read back where it was asked for,
  and there are signals up to 24 dB over their surroundings between 5216 and
  5248 MHz, which is where the network of ticket 08 is.
