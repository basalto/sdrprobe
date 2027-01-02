# 18 - One LTE band scan session

Status: resolved

## What to build

Put the LTE band scan's three passes behind one session that holds the phase and
the list, says where it wants the receiver and is told whether it moved.

The sequence was spread over `lte_runtime.c` and `lte_whose_runtime.c`, written
into `struct app` as three flags and three indices. The rule for a scan held
still had been put right twice, pass by pass (b294d45, b5fecff), and a tuning
the receiver refused ended the scan in four places without a word.

## What it is not

One engine for the GSM, LTE and 5G scans. Their walks have different reasons for
being what they are (ADR-0023).

## Comments

Done in 0.93.0: `src/tech/lte_scan_session.{c,h}`.

- The old and new code were run over 3000 made-up bands each, with refusals. With
  neither pauses nor gaps in the stream, 398 234 lines of tunings and final
  lists were identical. With pauses, 17 bands differ: an answer is now recorded a
  step after it is read, and a pause landing in that step has the cell asked
  again.
- Run on the B210 on 2027-01-01, two scans of band 20 each, in turn with
  0.92.0's: the same five cells and operators in all four, 135 to 137 s each.
- `--lte-scan` exits 1 when acquisition fails or a tuning is refused. It exited 0
  with a part of the list. `--lte-chain-band` and `--calibrate-band` stop too,
  where a refused tuning used to leave them on the best of what they had, and
  their last line says `no-tune`.
- The band picked is `app->lte.band_index` and no longer the scan's: it is there
  before any scan and outlives them.

Auto calibration's walk followed in 0.93.1, as `LTE_SCAN_FOR_REFERENCE`, a sweep
that ends at its first cell. Three things came out of it:

- **A refused tuning hung Auto.** The next step was asked for in an event the
  same pass then cleared, in both loops. `startup_obey()` is now the one place
  that tunes, and `check-startup-runtime` holds it.
- A refusal ends the LTE scan with its reason, as it does a band scan. It used
  to try the next channel, and a refused rate is refused at all 300.
- The band is the LTE tab's. It was always the lowest in reach, since nothing
  ever set the field. With GSM skipped by a local edit, on the B210: band 28
  took 179 s and found nothing, band 20 locked in 16 s at -3.63 ppm where GSM
  gives -3.61. On band 20 the old walk and the new chose the same cell.
