# 03 — PCFICH, PDCCH, and the resource blocks SIB1 sits in

Status: resolved
Blocked by: 02

Where the MIB is at a fixed place a receiver can find from the synchronisation
signals alone, SIB1 has to be *located*: how many symbols the control region
takes (PCFICH), then a downlink control message whose parity is masked by
SI-RNTI (0xFFFF), then the resource blocks it points at.

The search is the work. The control message can be in any of several candidate
positions in the common search space, at several aggregation levels, and the
only way to know which is to try each and see whose parity checks out -- the
same shape as the MIB's four scrambling offsets, but wider.

SIB1 is easier than the general case in two ways worth exploiting: it is
always in subframe 5 of even frames, and it always uses DCI format 1A or 1C on
the common search space.

## What must be checkable

- Which candidate positions the common search space contains, at each
  aggregation level, for a given cell identity and subframe. That is pure
  arithmetic over the cell identity and is where an off-by-one hides.
- That a wrong SI-RNTI finds nothing, which is what stops a false positive
  being reported as a cell's identity.

## Comments

**2026-09-05 — wontfix, for the reason the spec now carries.** Not because the
work is hard: because the message cannot reach this receiver.

The control region this ticket is about occupies the first one to three symbols
**across the whole system bandwidth**, with its resource-element groups
interleaved over every resource block for frequency diversity. The receiver
sees six blocks of the cell's fifty -- 1.08 MHz of 9 MHz, twelve per cent -- and
a control channel element is nine groups that the interleaver has scattered the
length of the band. Not one can be assembled, so there is nothing for a search
space to search.

The search-space arithmetic this ticket asks to check is also smaller than it
looks, and worth writing down so nobody re-derives it: for the **common** space
the candidates do not depend on the cell identity at all. 36.213 section 9.1.1
puts `Y_k = 0` there, so the candidates are simply
`L * ((0 + m) mod floor(N_CCE / L)) + i`, four of them at aggregation level 4
and two at level 8. The cell identity enters only the UE-specific space, which
SIB1 never uses. The ticket's "pure arithmetic over the cell identity" was
wrong about which space it meant.

Reopen if a six-resource-block cell turns up. Nothing else changes this.

**2026-12-28 -- reopened.** The B210 takes in the whole cell; the spec has the
measurement.

**First, a throwaway decode.** Extend `.scratch/lte-sib1/premise.py` over the
same recording until a transport block passes CRC-24A, before writing any C. If
it cannot be made to, that is the finding and nothing below is worth building.
Print the operator and the parity, and keep the tracking area code and cell
identity out of anything committed.

Then in C, one block in and transport-block bits out:

- Cell search on a decimated copy, then the wide grid of subframe 5, the
  channel for one, two or four ports, and the control format indicator.
- The control region needs the acknowledgement channel's groups removed before
  its elements are numbered, and the Master Information Block gives their
  count (`phich ... 1`, `1/6`). Getting it wrong shifts every candidate.
- The six common candidates, both formats. Format 1A carries its redundancy
  version. **1C does not**: it follows from the frame number, 0, 2, 3, 1 over
  successive even frames, so without a frame number all four are tried.
- The existing `lte_rate_dematch()` and turbo decoder, then CRC-24A.

What must also be checkable: a block without a whole subframe 5 is "not in this
block" and not a failure, and an odd frame finds nothing. The comment at the
top of `lte_dsp.h` saying SIB1 is not in these samples needs amending here.

**2026-12-28 -- the throwaway decode reads it.** `.scratch/lte-sib1/scratch_decode.py`,
over one second at gain index 45:

| | result |
| --- | --- |
| subframe 5 of even frames | control message found 50 of 50, CRC-24A passed 50 of 50 |
| subframe 5 of odd frames | nothing, 0 of 49 |
| the same search for another address | nothing, 0 of 99 |
| redundancy versions, in order | 1, 0, 2, 3, 1, 0, 2, 3 ... |
| the message | 144 bits, identical all 50 times |
| operator | **MCC 268, MNC 01**, not barred |

Neither prediction shares code with the decode: 268 is what GSM reads, and 01 is
Vodafone, which the band plan gives 801-811 MHz. The versions step through the
standard's 0, 2, 3, 1 though each was read from its own control message. Rate
matching, CRC-24A and the turbo decoder were this repository's own C, built as
a library, so tickets 01 and 02 have now met a real signal.

**Read one transmission at a time, with no combining**, so one sample block is
enough, as ADR-0030 assumes. It was run over the continuous recording, though,
and not over 8.5 ms blocks.

**One path is proven, and this cell exercises no other**: format 1A, aggregation
level 4, three resource blocks, localised and two ports.
Format 1C, level 8, distributed blocks, one and four ports and every
other bandwidth are transcription until a synthetic check or another cell
reaches them.

**2026-12-28 -- resolved.** `src/tech/lte_control.{c,h}` and
`src/tech/lte_sib1.{c,h}`, with `check-lte-control`, `check-lte-sib1` and
`make probe-lte-sib1`.

Over the three recordings, cut into blocks as the program cuts them:

| gain index | blocks | read | message absent | no whole subframe 5 | bad parity |
| --- | --- | --- | --- | --- | --- |
| 76 | 235 | 89 | 90 | 56 | 0 |
| 60 | 118 | 46 | 42 | 30 | 0 |
| 45 | 118 | 45 | 45 | 28 | 0 |

- **38% of blocks read**, which is the share that should hold the message. Every
  one is the same 144 bits.
- **About 5 ms a block, 6.5 at worst, against 8.5 ms of signal.**
- **`lte_cell_search()` cannot be used on a short block.** It wants a whole
  subframe 0, so the finder is told the cell and looks for its primary sequence
  alone. 06 has to hand over the identity, the ports, the acknowledgement
  channel's size and the frequency offset, all of which the narrow phase has.
- **The scratch script had the second gap wrong**: its interleaver turned over
  36 blocks where the standard says twice the gap, 18. srsRAN has a third
  answer, 92 in a cell of 50. Only 18 keeps every block inside the cell and
  used once, which is what the check asserts.
- **The reported level is the lowest that reads.** A message sent on eight
  elements begins with a whole one on four.

**What no check can see**: the acknowledgement channel's spacing. The writer
and the reader share it, and a wrong one passes both suites. The recording does
not read with it wrong, so 05's capture is what guards it. The extended
acknowledgement channel, one and four ports, and every width but 50 blocks are
checked against themselves only, and no cell here has them.
