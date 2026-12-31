# A SIB1 under another cell's

Status: done

Asked for on 2026-12-31: take cell 144's signal out so that 146's SIB1 reads
(760.95 MHz, ticket 11).

## What it does

- `nr_sib1_remove()` takes a message that read out of the samples: the control
  message and the SIB1 it points to. Both are encoded again, and how each
  subcarrier arrived is an average over its neighbours in the same symbol,
  within the blocks that are sent alike.
- What reads is taken out while another cell of its frequency in the look has a
  SIB1 still to be read, and a cell that said whose it is in an earlier look is
  read again for that. Then the cells left are asked once more, since the search
  does not order them by level. A look with nothing left to read does no more
  than before.
- `make probe-nr-sib1` always does it.

## Measured

Recordings of 2 s, in 25 looks of 80 ms: how many had a SIB1 of the cell that
read, on the same samples.

| MHz | cell | before | taken out, one pass | two passes |
|---|---|---|---|---|
| 760.95 | 144 | 13 | 13 | 13 |
| 760.95 | 146 | 0 | 9 | 9 |
| 783.75 | 190 | 13 | 13 | 13 |
| 783.75 | 191 | 9 | 13 | 13 |
| 3619 | 190 | 19 | 25 | 25 |
| 3619 | 191 | 13 | 13 | 13 |
| 3619 | 402 | 13 | 13 | 25 |

- A third pass read no more. With only the control message taken out 146 read in
  7 looks, and 191 at 783.75 MHz in 10.
- 146 was found by the search in 18 of the 25 looks, and 9 of those have a
  transmission in them. So all nine read. It is 268-06's and names no band.
- Every SIB1 of one cell in one recording is the same, bit for bit, and 146's
  is not 144's.
- The width of the average, 8 subcarriers, is not critical: 4 to 16 read the
  same, and 2 and 1 fewer at 3619 MHz.
- A message whose SIB1 does not read is left in, since taking out its control
  message would keep the second pass from finding it.
- Cost: 2 to 4 ms for each message taken out, and 20 to 40 ms to go
  through a cell again.
- Live on the B210, ten scans of band 28, five with one pass and five with two:
  146 was listed in seven and read in four of them. In the other three it was
  `unread` after 8 looks, two of those with two passes.
- Those scans list cell 402 at 783.75 MHz as well, as 268-03's when it reads:
  five times of nine. It was not in the recording, so whether it read before
  this is not known.

## Not done

- A look holds one transmission of 146 at most and the search passes it by in
  a quarter of them, so 8 looks are not always enough. Whether that is all there is to the three
  it missed was not looked into.
- What is on the second control symbol at 760.95 MHz is still not known.
