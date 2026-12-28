# 07 -- The LTE view says whose cell it is

Status: ready-for-agent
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
