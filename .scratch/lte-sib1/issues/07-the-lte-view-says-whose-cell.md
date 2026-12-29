# 07 -- The LTE view says whose cell it is

Status: resolved
Blocked by: 06

The operators, tracking area code, LTE cell identity and barred status beside
the Master Information Block, in the shape the GSM view uses.

- While the rate is borrowed the view says it is reading SIB1, because its live
  measurements have stopped and would otherwise look stalled.
- The two ways of not having an answer read differently (06).
- A **Read again** button, with its entry in `web/help.js`.
- An answer belongs to one cell and goes when the cell does, as the statistics
  table resets.

Look at it with `make screens NAMES="lte"`, and at GSM beside it. No committed
screenshot shows the two identifying numbers.

## Comments

**2026-12-28.** Done, v0.78.0. The Broadcast panel gains MCC / MNC, tracking
area code, LTE cell identity and barred status under the Master Information
Block. Where there is no answer a sentence says which of five it is: not read
yet, being read, out of this source's reach, refused by the receiver, or timed
out. The words are `lte_sib1_session_status()`'s, so the headless report and
the page agree.

- **An answer needs its identity and its carrier.** The session keeps the last
  cell it was shown, and a scan, a pick or a retune can leave that behind what
  is on screen. The view model compares both.
- **Read again is hidden where it cannot help**: while a read is under way, and
  on a source too narrow for the cell. It refuses under a scan or a recording.

Looked at over both LTE captures, GSM beside it, and live on the B210. Read
again went back to an operator in about 80 ms. With the gain at 0, so that a
read lasts, the two cases ticket 06 had only simulated were driven on the
device: leaving the tab mid-read gave the rate back, and Record mid-read gave
it back, wrote two seconds at 1.92 MS/s, and the read then resumed.

At 1400 x 900 the panel scrolls by about a line once the operator is in it.
