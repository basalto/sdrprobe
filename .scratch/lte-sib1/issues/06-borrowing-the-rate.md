# 06 -- Borrowing the whole-cell rate, live

Status: ready-for-agent
Blocked by: 03, 04, 05

ADR-0030 as a machine: narrow, widen, read, give back. It decides and the
runtime retunes, as `survey_session` does, so every transition is checkable
without a receiver.

- Widen once a Master Information Block has repeated, if the profile reaches
  the rate. The receiver is taken through the lease calibration uses, so the
  two cannot hold it at once.
- Give it back on a CRC-passed read, at the time limit, when the cell changes,
  and when the tab is left. A refused retune also ends at 1.92.
- One read per cell. A cell change or a request reads again; a failure does
  not retry by itself.
- `--lte-chain` does the same and prints what came of it.
- **Three outcomes, three sentences**: read; the receiver cannot sample this
  wide; nothing passed its CRC in time.

The time limit is to be measured, not chosen: how long the slowest of many live
reads takes, with margin. `does-it-help` has how.

30.72 MS/s is to be streamed once here, on any 100-block carrier or none, to
see whether it loses samples. Until then the ADR's last line stands.
