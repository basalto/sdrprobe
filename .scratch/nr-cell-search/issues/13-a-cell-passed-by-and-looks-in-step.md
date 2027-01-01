# Cell 146 stays unread in live scans

Status: resolved, 2026-12-31

Ticket 12 left cell 146 at 760.95 MHz `unread` in live scans although its SIB1
could be read from recordings. There were three causes, and each look of a
recording can be put under one of them.

## 1. The search passed it by

144 and 146 are of one mast and send their block at the same instant. 146's
secondary sequence is then under 144's and does not stand clear of the next
identity by the factor of 2 the search asks. In one live scan it was found in 1
look of 8, and in one recording in 15 of 70, where its broadcast reads in 48
when asked for by identity at 144's place.

Lowering the factor would let chance in: it already passes about one look in 25
of noise. `nr_cell_search_all()` goes by the broadcast's parity instead, for the
likeliest identity of each other root and for those already listed there.

| recording | looks | found before | after | broadcast read by identity |
|---|---|---|---|---|
| 174058 | 23 | 18 | 23 | 23 |
| 204503 | 70 | 65 | 70 | 70 |
| 204514 | 70 | 68 | 70 | 70 |
| 204525 | 70 | 15 | 48 | 48 |

It costs about 6 ms for each cell found. It also found 931 beside 930 in five
looks, with a frame number in step with 930's every time.

## 2. The looks kept step with what they were looking for

SIB1 comes every 160 ms and a look is 80. Looks at one frequency came 324 to
334 ms apart, two cycles and a little, so six in a row were at the same silent
half and 146 was found in all of them with nothing pointing to a SIB1. The
"one cell in 256" that `NR_SCAN_SIB1_LOOKS` was reasoned from took them for
independent.

`nr_scan_sib1_due()` ends each look 100 ms further round the cycle than the one
before at that frequency: three cover all of it, and eight begin at its eight
eighths. The same samples, runs of eight looks that end `unread`:

| recording | 146's SIB1 reads, of the transmissions in a look | 330 ms apart | 100 ms further round |
|---|---|---|---|
| 204514 | about 82% | 8% | 0% |
| 211515 | about 72% | 11% | 0% |
| 204503 | 15 to 70% | 10% | 0% |
| 204525 | about 50% | 17% | 10% |
| 211453 | about 40% | 31% | 17% |
| 211504 | about 28% | 34% | 33% |

## 3. What is left is reception

Where one transmission reads less than half of the time, the four that eight
looks hold are not always enough. More looks would help and take longer; that
was not done.

## Live

Ten scans of band 28 each time, not alternated, so the band may have changed
between them:

| | 146 listed | its SIB1 read |
|---|---|---|
| before | 7 | 4 |
| with 1 | 9 | 4 |
| with 1 and 2 | 10 | 7 |

## Checks

- `check-nr-dsp`: a planted pair the search passes by, and nothing beside one
  that is alone.
- `check-nr-scan`: eight looks at the eight eighths, however long a look takes.
- `check-nr-view`: a cell passed by is listed and followed; and SIB1 sent every
  160 ms reads within 4 looks for any search time. That last read 0 in 8 before.
- `check-pipelines`: `nr_n28_passed_by.bin`, where 146 was not named before.

## Comments

2027-01-01, after a review of the change:

- The search, what is beside each cell, and the broadcast are one call now,
  `nr_cell_search_all()`. The scan and `make probe-nr-sib1` had a copy each, and
  the probe's asked for nothing by name, so it found 146 in fewer looks of
  204525 than the table above says.
- `check-nr-dsp` had one pair of levels, 0.6 and 0.28. Over eight draws the plain
  search names the weaker cell in none at 0.29 and in all at 0.33, and its
  broadcast reads in all from 0.28. So it counts over 0.28 to 0.33 and four
  draws. It also has a third cell, over the second and of its root: the second
  is then found only when it is asked for by name.
- `check-nr-view` took 105 s, for 512 scans of the whole band. It looks at one
  frequency alone in all but four of them, and takes 18 s. Without the spacing it
  still fails.
- "About 6 ms for each cell found" was measured on an idle machine. The review
  measured 8.5 to 11.8 ms with other work running.
