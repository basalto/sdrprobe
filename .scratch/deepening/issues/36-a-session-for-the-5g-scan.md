# 36 - A session for the 5G scan

Status: resolved

## What to build

The LTE, FM and GSM scans each have a session that says where it wants the
receiver. The 5G scan's sequence was in `nr_runtime.c` among the ring, the
buffers, the lease and the sidecar, and could be checked only through all of
them.

## Comments

Done in 0.95.7: `src/tech/nr_scan_session.{c,h}`, with `check-nr-scan-session`.
`check-nr-view` is unchanged and still says where the receiver is left.

- `nr_scan.h` keeps the bands, the raster and which cells stay.
- Whether SIB1 can be asked for is settled when a scan begins. It was asked for
  again before each look, of things that do not change while one runs.
- Following one cell between scans stays in `nr_runtime.c`. It shares the look's
  buffers and the ring with the scan, and a file of its own would take both.
- The headless scans of the six 5G captures are the same as before.
- **`nr_n78_weak_cell.bin` does not always give the same answer under load**, and
  did not before: of 48 runs, 24 at a time, 30 agreed with the usual one in the
  old binary and 28 in this one. Which samples a look is given depends on how
  far the file's own thread has read. Cells and reads stayed; the levels moved.
- On the B210, band 28 was scanned with both, and read 268-01, 268-03 and, with
  this one, 268-06.
