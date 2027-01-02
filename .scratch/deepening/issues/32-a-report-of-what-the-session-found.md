# 32 - `--decode` prints what the session found

Status: resolved

## What to build

`headless_run.c` decoded GSM's broadcast a second time to print it, ran TETRA's
and SRD's sessions itself, and remembered what it had said in six function-level
statics. Have each `update_*()` hand out its session's event, and print that.

## Comments

Done in 0.95.3. `src/app/decode_report.c` is the printing, with its own state.

- Output is the same over 23 runs on the captures, 5G and a survey included,
  with the two clock fields masked.
- `print_broadcast()` was a copy of `gsm_read_broadcast()`. The event had the
  message in it and `update_gsm_sch()` dropped it.
- The browser and the report now go through the same step, so the debug log has
  TETRA's and SRD's lines on a scripted run as well.
- Where the 2-FSK remote's fields are was written out three times.
  `srd_remote_fsk_read()` has it now, in `srd_frame.c`.
- Each technology keeps its own event (ADR-0023).
- LTE's is still read as a change in the session's counts.
- FM's report, like LTE's, still compares the session with what it printed last.
