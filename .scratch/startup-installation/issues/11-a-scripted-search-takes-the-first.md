# 11 - A scripted search takes the first reference it finds

Status: ready-for-agent

`--calibrate auto` locks on the first GSM carrier that passes the gate. The
browser's Auto measures a second and refuses when the two disagree. ADR-0024, as
amended 2027-01-02, says both should.

`startup_session.c` sets `cross_check` to 0 when a search begins. It was 1 until
f7ba192 (2026-09-15), which says what it does and not why. Only `startup_begin(app, 1)`,
from the browser, turns it on.

## What to do

- Have the scripted search ask for the second reference. A named channel still
  must not: `--calibrate gsm --arfcn N`, and the Calibration tab's Start.
- Report a disagreement as a run that did not lock, with both numbers.
- Update `CLAUDE.md` and the comment on `cross_check` in `startup_session.h`.

## Checks

- `check-startup-session` asserts that a search asks for a second opinion unless
  the caller named the channel.
- Time it on air before and after: the second reference costs a verification
  and a measurement, and the time limit of a scripted run has to allow for it.
