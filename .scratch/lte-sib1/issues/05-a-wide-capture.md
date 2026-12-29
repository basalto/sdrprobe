# 05 -- A capture of the whole cell, and a program that reads it

Status: resolved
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

## Comments

**2026-12-28 -- resolved.** `./sdrprobe headless --file
testfiles/lte_b20_wide.bin --earfcn 6300 --sample-rate 15360000 --decode
--once` prints a `SIB1` line: MCC 268 MNC 01, band 20, not barred.
`src/tech/lte_sib1_session.{c,h}` decides when to look, with
`check-lte-sib1-session`.

- 24 sample blocks, 204.8 ms, from the gain index 45 recording. The cell its
  decimated copy gives is the one that decoded 101 of 101 times live.
- **It catches what the unit suites cannot.** With the acknowledgement
  channel's spacing made wrong, both pass and this reads no SIB1.
- **30.72 MS/s is refused, which is less than this ticket asked.** A block is
  4.3 ms there, under half a frame, so the narrow chain finds no cell in one.
  A capture that wide would need blocks joined first, and there is none.
  **Accepted since v0.80.0**, with them joined (`lte_narrow_add()`).
- A capture sampled wider than its cell needs is read too.
- The sidecar holds the physical cell identity beside the other two numbers.
