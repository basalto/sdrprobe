# 06 -- Borrowing the whole-cell rate, live

Status: resolved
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

## Comments

**2026-12-28, from 05.** Two things to design for:

- **EARFCN 6300 holds two real cells.** One live walk confirmed both, 101
  blocks of one and 15 of the other. `lte_sib1_session` forgets a message when
  the identity changes, so a carrier that alternates would borrow the rate
  again at each change. One read per cell has to mean per identity, remembered,
  and not per change.
- **While the rate is borrowed, do not run the narrow chain as well.** Playing
  the wide capture in the Viewer does both on every block, takes a whole core
  and handled about 330 blocks where some 1000 went by. SIB1 alone is about
  5 ms of each 8.5.

**2026-12-28 -- resolved.** `src/tech/lte_sib1_session.{c,h}` decides,
`src/runtime/lte_sib1_runtime.c` moves the receiver, with
`check-lte-sib1-session` and `check-lte-sib1-borrow`. In the Viewer, `--decode`
and `--lte-chain`. On EARFCN 6300 the excursion is about 70 ms: 45 to widen, a
block or two to read, 5 to go back.

**The time limit is 4 s.** A scratch build that read again after every answer,
45 s at each gain index:

| gain index | RS-SINR, dB | reads | median s | 95% | slowest | no read in 10 s |
| --- | --- | --- | --- | --- | --- | --- |
| 38 | about 30 | 231 | 0.03 | 0.06 | 0.14 | 0 |
| 20 | 12 to 16 | 232 | 0.03 | 0.06 | 0.18 | 0 |
| 10 | 4 to 8 | 215 | 0.03 | 0.12 | 0.20 | 0 |
| 5 | 1 to 6 | 51 | 0.50 | 2.09 | 3.23 | 0 |
| 0 | 0 to 4 | 4 | 4.39 | | 7.68 | 2 |

Four seconds holds every read down to about 3 dB. Below that a longer wait
mostly keeps the measurements stopped. That is one cell, made weak by turning
the gain down, and not a distant one.

- **Over 700 borrowings, two rate changes each, and the B210 never stopped
  delivering.** A rate change restarts the stream, which `app_runtime.c` warns
  can wedge this board.
- **The checks missed a fault the live log showed.** The Viewer's `now` and
  `monotonic_seconds()` start at different times. The limit was measured
  between the two, so in the Viewer it would never have passed. The adapter
  reads one clock now.
- **The serve loop slept through most of the blocks.** Its 20 ms wait suits a
  65 ms block. While the rate is borrowed it is 1 ms, and a 4 s read tries 243
  blocks where it tried 125. Some 470 go by.
- It waits for a recording or a drift check, and a recording gives the rate
  back first, so nothing is recorded at a rate nobody chose.
- 30.72 MS/s is in ADR-0030.
- Asking again is `lte_sib1_session_again()`; the button is 07's.
