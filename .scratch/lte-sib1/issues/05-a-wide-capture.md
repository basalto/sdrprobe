# 05 -- A capture of the whole cell, and a program that reads it

Status: ready-for-agent
Blocked by: 03, 04

Nothing above the Master Information Block can be checked without a receiver
until a wide capture exists and `--file` accepts it.

- `testfiles/lte_b20_wide.bin`: 15.36 MS/s, 16-bit, EARFCN 6300, about 200 ms
  (12 MB), cut from a recording the scratch decode has read. SIB1 is sent every
  20 ms and its four versions take 80, so 200 ms holds ten.
- Gain index 45 or 60, not `max`, which rails here.
- Its sidecar holds the tracking area code and LTE cell identity for the check
  to compare with. The sidecar is gitignored; those two numbers appear nowhere
  else.
- `--file` with `--technology lte` accepts 1.92 x 2^n and still refuses the
  rest. A **live** `--sample-rate` that disagrees with `--earfcn` is still
  refused: the wide rate is borrowed, not asked for (ADR-0030).
- The cell and its bandwidth come from the capture's own decimated copy.

## What must be checkable

- `check-pipelines` reads MCC 268 and the operator's MNC, and matches the
  sidecar's two numbers without printing them on a failure. A missing capture
  is a skip, as elsewhere.
- Decimating keeps the answer: the narrow chain reads the same cell and
  bandwidth from the wide capture as it did live.
