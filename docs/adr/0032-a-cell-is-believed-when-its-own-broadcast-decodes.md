# A cell is believed when its own broadcast decodes

## Status

accepted; recorded 2027-01-02

## Context and decision

A cell search matches synchronisation sequences, and it can match a sidelobe
or a neighbour. It makes the same mistake in every block, so a false identity
repeats as faithfully as a true one. On EARFCN 3625, PCI 410 was reported in 29
of 352 blocks and never decoded, while two real cells at the same reference
power decoded routinely.

**What establishes a cell is its own broadcast passing parity.** That message
is scrambled with the cell's identity, so it cannot pass under a wrong one
except by chance. This holds for LTE and for 5G.

- `--lte-chain` calls an identity `confirmed` only after two decodes. One seen
  often and never read is `unread`, which is an answer of its own.
- A cell is recalled from one block to the next, or taken out of the samples to
  look beneath it, only once its broadcast has been read.
- A cell found only beneath another one is reported only if it reads.

**A band scan is the exception, and it says so.** It also lists an identity
that came back twice when its channel was asked again, marked `unread`. Chance
rarely names the same identity twice, but a repeating artifact can.

## Considered options

- **A threshold on sightings** -- rejected: any that admits the real cells on
  EARFCN 3625 also admits 410.
- **A stricter correlation threshold** -- rejected: real cells that share a
  channel lower each other's scores, so it drops them first.
- **List only what reads, in scans too** -- it would leave no false entry, and
  no sign of a weak cell either.

## Consequences

- A weak real cell may be reported as `unread`, or not at all. That is the
  price, and the reason the word is not "absent".
- Work goes into reading weaker broadcasts -- adding up copies, taking a
  stronger cell out -- and not into loosening what counts as a cell.
- A new cellular technology needs a parity-checked broadcast before it can
  claim a cell.
