# Whose each cell of an LTE band scan is

Status: ready-for-human

Split from ticket 51. An LTE band scan listed channel, identity and
correlation; the operator, tracking area and cell identity showed only for the
one cell the receiver was parked on.

## What it does

The operator suggested asking after the scan, and that is what makes it cheap:
the sweep tries hundreds of channels and only a few hold up.

After the confirmation pass, each cell left is found again at 1.92 MS/s, its
broadcast says how wide it is, and its SIB1 is read at the rate that takes. The
receiver is back at 1.92 MS/s before the next one.

- The page's list has columns for the operator, tracking area code and cell
  identity. A cell with no answer says why.
- `--lte-scan` prints a `sib1` line under each `cell`, with the band and
  operators only. The other two name a mast.
- A calibration's scan does not ask: it wants a carrier and not its owner.
- Stop ends the pass and gives the rate back. The cells not reached say `not
  asked`. The view then reads the cell it was left on, as it always does.
- Opening Calibration holds the pass still. It begins the same cell again after.
- A cell the receiver will not tune to says so, and the next one is asked.
- A cell the scan could not read is filled in if the page reads it later.

## Measured, 2026-12-30, B210

Band 20: three cells, all read, 1.0 s for the pass after a sweep of 120. Band 7:
four cells, each 10 or 20 MHz wide.

A cell that cannot be read costs 0.2 s to settle and then about 1.4 s if its
broadcast never reads, or 4 s if its SIB1 does not.

## Two faults this found

The first band 7 scan did not read PCI 419, which has 21 dB of RS-SINR. The
pass alone, forty times over those four cells, failed 40 of 160. Both faults
were there before, and the LTE view had them too.

- **Silence read as a broadcast**, 28 of the 40. After a retune the B210 can
  still send about 4 ms of exact zeros. Zeros decode to a message of zeros, and
  its parity is zeros too: a cell six blocks wide with one port.
  `lte_mib_decode()` refuses silence now. The view had been saved by wanting
  two broadcasts that agree.
- **An offset 2 kHz out.** One block's frequency offset can be more than 1 kHz
  wrong, and the correction from the turn between two slots wraps there. Every
  block after it was then read in the wrong place. `slot_wrap()` in
  `lte_sib1.c` tells by the turn inside a slot.

With both fixed, SIB1 read in all 233 of the passes whose broadcast had read.

## Not done

- **PCI 59 at 2640 MHz sometimes goes unread**, 7 passes of 60 in one run and 24
  in another. The search settles on a shadow about 30 kHz away for a run of
  blocks, or finds the primary sequence at 0.99 and refuses the secondary. That
  is `lte_cell_search_all()`, and the view's search does it too.
- One cell is listed for each carrier, as before, so a second cell sharing the
  channel is not asked.
