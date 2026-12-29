# 04 - The cell search looks at one half-frame in thirteen

Status: done

Ticket 03 put EARFCN 6200's missed runs down to a lucky first sighting. That is
wrong. PCI 28 can be read in blocks where the search does not find it.

## Cause

`pss_detect_scan()` correlates the first 9600 samples of a block, one half-frame
of the 13 a 131072-pair block holds, because "searching further finds the same
cell". That holds for a cell on its own. At 6200 others share the channel, and
their strength changes over tens of seconds. In a bad spell a wrong root wins
that one half-frame, and nothing after it can recover.

The hold cannot help: it needs a cell that has been read once.

## Measured, 2026-12-29, B210, gain index 38

Blocks in which PCI 28 was found. Every one of them also read its broadcast.

| capture `lte_earfcn6200_20261229-` | blocks | `lte_cell_search` | `_search_all` | added up | told where |
| --- | --- | --- | --- | --- | --- |
| 141806 | 118 | 114 | 114 | 118 | 118 |
| 141818 | 118 | 77 | 79 | 118 | 118 |
| 141831 | 118 | 107 | 107 | 118 | 118 |
| 141844, bad spell | 118 | 45 | 47 | 111 | 110 |
| 142522, bad spell | 44 | 18 | 18 | 37 | 36 |
| 142548, bad spell | 44 | 9 | 11 | 41 | 41 |
| all | 560 | 370 | 376 | 543 | 541 |

"Added up" squares each root's score, sums it over 13 half-frames, takes the
three best places of each root, names each from every secondary sequence with the
1.2 ratio of `lte_cell_measure_at()`, and then reads the broadcast. "Told where"
is that measurement at PCI 28's known place, so it is about the most there is.

Identities other than 28 also pass the 1.2 ratio, up to about one a block. **None
of them read a broadcast**, so the broadcast is the gate and the ratio is not.

24 live runs of 5 s found and read 28 in 60 to 71 of about 70 blocks each.

## What the fix has to settle

- **Cost.** The prototype correlates directly and takes 104 to 117 ms a block of
  68.3 ms, against 16 to 20 ms for the search and its read. It needs a transform,
  or fewer half-frames.
- **An uncalibrated receiver.** The prototype assumed no frequency offset, which
  is right for the B210 only. The search's sweep of whole subcarriers has to stay.
- **Where.** In `lte_cell_search()` it would reach the LTE view, `--lte-chain`,
  calibration and the band scan at once.
- **The band scan's own rules**, `src/runtime/lte_runtime.c`: another identity in
  between resets the count of sightings, and the confirmation pass asks which
  cell is strongest and not whether this one is there. One broadcast read could
  settle both.

## Not known

The runs of 09:40, which never found 28, were not recorded. They named PCI 27 in
21 and 30 blocks and never read it. Reading 28 under root 0 did not give 27 in
any of 298 blocks, so 27 looks like another cell. Whether adding up would have
found 28 then is not measured.

The captures are in `captures/`, which is not in git.

## Comments

### 2026-12-29, built

`lte_cell_search()` adds up every half-frame through a transform, follows the
crystal's error, tries all three roots and takes the one whose two sequences are
strongest together. The secondary sequence has to beat the rest by a factor that
is stricter when fewer symbols were added.

706 blocks, the captures above with the three in `testfiles/` and EARFCN 3475
and 3625:

| | before | after |
| --- | --- | --- |
| blocks that name a cell | 510 | 680 |
| blocks whose broadcast reads | 453 | 649 |
| of those, the three bad spells (206 blocks) | 72 | 154 |
| search and read, a block of 68.3 ms | 10 to 18 ms | 23 to 28 ms |

No cell was named in 1850 looks, of four lengths, at noise and at captures
without LTE. The largest factor over a whole block was 1.244 against the 1.3
asked for.

The band scan reads broadcasts now, counts each identity on its own, and
confirms with the same looks (`struct lte_scan_looks`). Carriers listed on the
B210, old and new taking turns:

| | carriers | before | after |
| --- | --- | --- | --- |
| band 20 | 3 | 3, 3, 1, 2, 3, 2 | 3, 3, 3, 3 |
| band 8 | 2 | 1, 2 | 2 |
| band 3 | 4 | 3 | 4 |

"After" is the program as it stands. A version before it did 2, 3 on band 20, 2,
2 on band 8 and 4 on band 3. Its miss was EARFCN 6400: the sweep read PCI 402
there and the confirmation then dropped the carrier, because only 190 answered.
The last looks give the entry to the cell that reads.

**It finds PCI 28 less often than the prototype did in the bad spells.** Over the
six captures of 6200 it names and reads 28 in 508 blocks of 560, and in 512 when
every cell it names is counted, against 543. The prototype read the broadcast of
every identity it could think of, up to nine a block. Of the 206 bad blocks:

| | 28 read |
| --- | --- |
| as built, one cell | 154 |
| as built, every cell | 158 |
| every root, without the coherence gate on neighbours | 164 |
| the same, three places of each root | 164 |
| the same, the factor at 1.2 | 171 |
| the same, no factor at all | 181 |

More places are worth nothing. Without the factor the one cell named is right
in 153, so loosening it buys nothing where one cell is asked for. A recalled
cell needs neither gate, so the hold makes up some of this once 28 has been read.

What the constants in `src/tech/lte_dsp.c` rest on: the factor passed in 660 of
the 676 blocks whose broadcast could be read then. In 277 blocks without LTE it
came to 1.244 at most over a whole block, 1.34 over five symbols and 1.51 over
two. Of 679 blocks, the cell chosen could be read in 607 by the primary sequence
alone, 614 by the secondary and 648 by both.

**Auto calibration** takes its LTE reference by the same rule as the band scan,
so a cell that reads is taken at the first look, and an identity seen twice
counts with another in between.

**Two carriers hold a second cell.** 6400 has PCI 190 and 402, and 6300 has 59
and 156. All four read their broadcasts in recordings of 6 s. The scan lists one
cell a carrier, so which one it names can change between runs.

Still not known: whether this would have found 28 in the runs of 09:40, which
were not recorded.
