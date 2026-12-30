# Everything a cell says, on its page

Status: ready-for-human

Asked for by the operator: every view should show all the program reads, such
as the TAC and LAC. Built 2026-12-30 for 5G, LTE and GSM.

## Done

- **5G**: tracking area and cell identity in the list, and a panel with the
  rest of one cell: the band it names, barred, frame number, block index, how SIB1 is
  sent, both sequence numbers, the next best SSS and the frequency offset.
  Clicking a row chooses the cell.
- **LTE**: the band the cell names.
- **GSM**: the channels a cell uses (System Information 1) and its neighbours
  (type 2) were one list, so the page showed whichever came last. They are two
  now, both listed, with the last message read. On ARFCN 69 they share no
  channel, and 69 itself is among the neighbours.

One scan with the B210 listed eight cells. All six that gave an operator gave a
cell identity, and five a tracking area: the 268-01 cell sends none, which the
page shows as `none` and not as unread.

The values name masts. 5G's are in no log or report, and no committed picture
or ticket has any. The headless GSM and LTE decodes print theirs, as before.

What the scan counts for itself is not shown: how many periods and looks it
added up, and where in a period a block came.

## Not done

- Operator, tracking area and cell identity for each cell of an LTE band scan.
  Each needs a look at the whole-cell rate, so a scan gets slower.
- Broadcast but not decoded: GSM access and GPRS fields and types 2bis and
  2ter, LTE and 5G minimum levels, 5G reference power and quality, TETRA time
  slot, frame, main carrier and services, RDS alternative frequencies, clock
  and programme type name, ADS-B climb rate, squawk, category and surface
  positions, and a table with a row for each aircraft.
