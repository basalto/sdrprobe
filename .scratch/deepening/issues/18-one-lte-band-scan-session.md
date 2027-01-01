# 18 - One LTE band scan session

Status: ready-for-human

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
- **It has not been run on a receiver.** The B210 was in use. The thing to look
  at is one `--lte-scan 20` against 0.92.0's.
- `--lte-scan` exits 1 when acquisition fails or a tuning is refused. It exited 0
  with a part of the list. `--lte-chain-band` and `--calibrate-band` stop too,
  where a refused tuning used to leave them on the best of what they had, and
  their last line says `no-tune`.
- The band picked is `app->lte.band_index` and no longer the scan's: it is there
  before any scan and outlives them.

Left: `startup_session.c` walks an LTE band of its own for Auto calibration. It
stops at the first cell that holds, so it is another walk over the same rules,
and could be a purpose of this one.
