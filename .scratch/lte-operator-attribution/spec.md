# Which operator is each decoded cell

**2026-12-29: the cells say so themselves now.** The B210 takes in the whole
carrier (ADR-0030), and SIB1 names the operator. Read live with
`--lte-chain --earfcn N`:

| EARFCN | DL MHz | Cell    | SIB1        | Operator | Runs that read it |
| ------ | ------ | ------- | ----------- | -------- | ----------------- |
| 6200   | 796.0  | PCI 28  | MCC 268 MNC 06 | MEO      | 1 of 1 |
| 6300   | 806.0  | PCI 156 | MCC 268 MNC 01 | Vodafone | 2 of 2 |
| 6400   | 816.0  | PCI 402 | MCC 268 MNC 03 | NOS      | 1 of 1 |
| 3475   | 927.5  | PCI 330 | MCC 268 MNC 02 | DIGI     | 4 of 5 |
| 3475   | 927.5  | PCI 394 | MCC 268 MNC 02 | DIGI     | 3 of 3, v0.80.1 |
| 3475   | 927.5  | PCI 395 | MCC 268 MNC 02 | DIGI     | 2 of 3, v0.80.1 |
| 3625   | 942.5  | PCI 402 | MCC 268 MNC 03 | NOS      | 4 of 4 |

**Later the same day the receiver went back to the room September's readings
came from.** Every band it reaches was scanned and each carrier walked. SIB1 of
every cell that gave one:

| EARFCN | DL MHz | Band | Cells | SIB1 | Operator |
| ------ | ------ | ---- | ----- | ---- | -------- |
| 6200   | 796.0  | 20 | 28                | 268-06 | MEO      |
| 6300   | 806.0  | 20 | 59, 156           | 268-01 | Vodafone |
| 6400   | 816.0  | 20 | 190, 402          | 268-03 | NOS      |
| 3475   | 927.5  | 8  | 330, 407          | 268-02 | DIGI     |
| 3625   | 942.5  | 8  | 190, 402          | 268-03 | NOS      |
| 1300   | 1815.0 | 3  | 59                | 268-01 | Vodafone |
| 1500   | 1835.0 | 3  | 190, 402          | 268-03 | NOS      |
| 1700   | 1855.0 | 3  | 97, 348, 349      | 268-06 | MEO      |
| 1875   | 1872.5 | 3  | 335, 486          | 268-02 | DIGI     |
| 103    | 2120.3 | 1  | 59, 158           | 268-01 | Vodafone |
| 300    | 2140.0 | 1  | 402               | 268-03 | NOS      |
| 500    | 2160.0 | 1  | 177               | 268-06 | MEO      |
| 2950   | 2640.0 | 7  | 59                | 268-01 | Vodafone |
| 3150   | 2660.0 | 7  | 190, 191          | 268-03 | NOS      |
| 3350   | 2680.0 | 7  | 210               | 268-06 | MEO      |

Band 28 gave no LTE cell. PCI 59 is back on 6300, where September had it.
PCI 96 on 1700, 191 on 1500 and 190 and 191 on 300 read a broadcast and no
SIB1. The scan missed 6200, which was walked because it was known.

The codes are measured; the names beside 01 and 02 are the usual ones for those
codes and agree with the band plan below. Every attribution made below from
the band plan came out right, and ticket 01's carrier is NOS's.

The 3475 miss was at gain 30, where no Master Information Block decoded either.
Few decoded there at any gain until v0.80.1: ticket 02.

Everything from here down was written when 1.92 MS/s was the limit, and is kept
as the argument it was.

The LTE chain names a cell by its Physical Cell Identity and nothing else.
That is not an oversight: the operator's identity rides in System Information
Block 1, SIB1 rides the whole carrier, and the carrier is 4.5 or 9 MHz against
the 1.92 MS/s the decoder takes (`.scratch/lte-sib1/spec.md`). **Nothing in
the LTE chain has ever read an MCC, an MNC or a cell global identity, and
nothing here proposes that it should.**

So the question "whose cell is that" is answered outside the decoder, by
where the carrier sits in the licensed band plan. This file records what that
attribution is at the `site-a` site, how much of it is measured and
how much is inference, and the one carrier it cannot place.

Site: reference-site. Recorded as `site-a` in the
configuration, which carries no geography -- worth knowing before comparing
any of this with a sweep taken elsewhere.

The neighbourhood is as precise as this file goes, and deliberately: it is
enough to say which cell sites are in range, which is all the attribution
argument needs, and `.scratch/` is committed and pushed like the rest of the
repository. A street address would be published with it.

## What the receiver decoded

Band 20, from `--lte-chain` and the captures under `captures/`:

| EARFCN | DL MHz | Cell                                   | Reads |
| ------ | ------ | -------------------------------------- | ----- |
| 6200   | 796.0  | PCI 28, 50 blocks (9 MHz), 2 ports     | 158 messages / 175 |
| 6300   | 806.0  | PCI 59, 2 ports                        | 215 / 292 |
| 6400   | 816.0  | none confirmed                         | -- |

Band 8, the second row re-walked live on 2026-09-06:

| EARFCN | DL MHz | Cell                                    | Reads |
| ------ | ------ | --------------------------------------- | ----- |
| 3475   | 927.5  | PCI 330, 25 blocks (4.5 MHz), 4 ports   | 264 / 292 |
| 3625   | 942.5  | PCI 402, 25 blocks, 2 ports, -35.1 dBFS | 119 / 122 looks, `confirmed` |
| 3625   | 942.5  | PCI 190                                 | 0 / 9 looks, `unread` |

The two cells on 3625 have changed places. The 2026-09-06 note in
`.scratch/lte-more-per-carrier/issues/01-every-cell-on-the-carrier.md` has
PCI 190 as the one that decodes; a 254-block run the same day has PCI 402
reading 119 messages and PCI 190 reading none. Both are real, and which one
wins is a level question that moves.

## What GSM decoded, at the same site

GSM does carry the operator's identity in a broadcast this receiver can read,
and four channels place four holders on the 900 MHz band without appealing to
any table:

| ARFCN | MHz   | Result                                             |
| ----- | ----- | -------------------------------------------------- |
| 69    | 948.8 | MCC 268 **MNC 03 (NOS)**, LAC 4010 -- capture, off air since |
| 113   | 957.6 | MCC 268 **MNC 06 (MEO)**, LAC 8420 -- live          |
| 14    | 937.8 | BSIC 10, **NCC 1** -- live, no System Information in 25 s |
| 44    | 943.8 | nothing on air                                     |

NCC 1 at 937.8 is neither NOS's 7 nor MEO's 4, so it is the third operator;
that is an ordering argument, not a decode, and the MNC there is still unread.

## The licensed band plan, and where it fails

Band 20 is unambiguous and the three blocks are 10 MHz each: MEO 791-801,
Vodafone 801-811, NOS 811-821. Every decoded carrier is centred on its
block -- 796, 806, 816 -- and PCI 28's 50 blocks occupy 791.5-800.5, inside
MEO's. The fit is corroboration and not coincidence.

Band 8 is where the published table breaks. spectrum-tracker gives DIGI
925-930, Vodafone 930-935 and 935.1-940.1, NOS 943.1-950.9, and **no band 8
allocation for MEO at all** -- which the ARFCN 113 decode above refutes
outright. So its edges near 940-943 cannot be trusted either, and that is
exactly where a decoded carrier sits.

- PCI 330 at 927.5 occupies 925.25-929.75, inside DIGI's 925-930, whose
  rights run 17.01.2022 to 17.01.2042. A 4.5 MHz carrier centred in a 5 MHz
  block is as tight a fit as band 20's.
- PCI 402 and PCI 190 at 942.5 occupy 940.25-944.75, straddling what the
  table calls unassigned and the bottom of NOS. That is ticket 01.

## Not tickets yet

**EARFCN 6400 confirms nothing.** *(Out of date: on 2026-12-29 PCI 402 decoded
239 of 253 looks there on the B210.)* 816 MHz is NOS's own band 20 block, it is
the one band 20 channel with no confirmed cell here, and
`.scratch/lte-cell-search/issues/05-the-broadcast-channel-on-air.md` records
that the capture misreads the cyclic prefix. Whether that is a weak cell, no
cell, or the decoder giving up on a weak one is unmeasured, and the three
answers want different work.

**CellMapper cannot be read by an agent.** The map is behind a login and the
`api.cellmapper.net` response body opens by forbidding programmatic use of the
data. Anything it can settle has to be settled by a person, which is what
makes ticket 01 `ready-for-human` rather than `ready-for-agent`.
