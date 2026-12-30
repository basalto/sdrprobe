# 5G in the browser

Status: done

A **5G** tab: a button that scans band 78 and stops it, the cells it finds with
their operators as they come in, and a waterfall with a mark at the cells.
Built 2026-12-30.

The scan was one function that did not return until it was over. It is
`nr_scan_begin()` and `nr_scan_step()` now, called by the serve loop and by
`--nr-scan`, which prints the same bytes as before over all four recordings and
refuses the same two.

## Measured on the B210

- A scan started from the page took 24.7 s and found eight cells: 59 is
  268-01's, 190, 191 and 402 are 268-03's, 703 and 981 are 268-06's, and 982
  and 983 did not read. Two run headless took 28.3 and 30.0 s.
- A pass of the serve loop with a look to search took 224 ms in one that was
  logged and 330 at worst, retunes included. The page is fed between looks, so
  no thread was added for it.
- With no scan running, a block of 8.5 ms takes about 9 to process at 15.36
  MS/s, so the server uses a whole core while the tab is open and drops some
  blocks. A scan takes its samples from the ring and loses none by it.

## Decided here

- The arrangement is the other decode views': the button, the waterfall, the
  list. The list has about ten rows here, so the waterfall is the larger.
- The receiver is left on the strongest cell when a scan ends or is stopped.
- If something else moves the receiver, the scan ends and says so. The receiver
  stays where it was put, back at 15.36 MS/s.
- A served recording is gone through once in a scan, and a look has no join in
  it. So one of 80 ms, as `nr_n78_control.bin` is, is too short to scan from
  the page. `--nr-scan` reads it.
- GSM is measured at 2 MS/s whatever rate the receiver was at
  (`gsm_measuring_rate()`). Its tone is judged against the whole span, and from
  the 5G tab's rate a calibration missed one 20 dB over the noise.
- The tracking area and cell identity are not sent to the page. Changed the
  same day at the operator's request: see
  `.scratch/web-visualization/issues/51-everything-a-cell-says.md`.
