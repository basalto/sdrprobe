# What an LTE cell says about 5G, and which blocks a cell has

Status: resolved

## Asked for

- Read an LTE cell's System Information Block 2 for whether 5G is offered around
  it, by operator, and System Information Block 24 for the 5G frequencies it
  names. By itself, after the operator, in the live LTE view and in the last
  pass of a band scan, within the one 4 s limit of ADR-0030.
- Say "offered" or "not indicated", and never that there is no 5G: a cell has no
  way to say so.
- Make each 5G frequency open in the 5G view, which then looks there alone.
  Where it cannot, say why.
- List every system information block a cell has, LTE and 5G: which message
  brings it, how often, whether it is broadcast or on demand, and what it holds.

## Not asked for

Access limits, the contents of neighbour lists, and operators from 5G cells whose
blocks are at 15 kHz.

## Tickets

1. `01-the-messages.md`: the readers, and what they were compared with
2. `02-where-they-come.md`: finding a message that may be in any subframe
