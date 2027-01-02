# 5G runs at its own rates, and needs a wideband receiver

## Status

accepted; recorded 2027-01-02. Extends the reasoning of ADR-0014 and ADR-0030
to 5G.

## Context and decision

5G's numbers, like LTE's, are whole only at multiples of its subcarrier
spacing. Its synchronisation block is 240 subcarriers wide, where LTE's signals
fit in 72, so LTE's 1.92 MS/s cannot hold it.

**The search runs at 512 samples to a symbol**: 7.68 MS/s where a band sends
its block at 15 kHz spacing, and 15.36 where it sends it at 30. **SIB1 is always
read at 30.72 MS/s**, because its control channel may be 17.28 MHz wide.

**A scan does the two in separate passes**: it finds the cells at the search's
rate, then goes back to each frequency at the wider one. A receiver that cannot
reach the band's search rate is refused before anything is tuned. That is every
RTL-SDR, and there is no reduced mode for one.

## Considered options

- **30.72 MS/s throughout** -- one pass, but four times the samples of the
  narrower search on every tuning, most of which hold nothing.
- **Resample from another rate** -- rejected for ADR-0014's reason: a filter
  ahead of every correlation, to serve a rate 5G does not use.
- **Search only part of the block on a narrow receiver** -- the primary
  sequence is 127 subcarriers, 1.9 MHz at 15 kHz, but the broadcast channel
  needs all 240, and without it no cell is established (ADR-0032).

## Consequences

- 5G is out of reach of the receiver most people have.
- A recording at the search's rate finds cells and cannot say whose they are.
  It reports them as `unasked`, not as having no SIB1.
- SIB1 is read only at its block's own spacing. A cell that mixes 15 and 30 kHz
  is also `unasked`.
- A look is 80 ms without a break, longer than a sample block. It comes from
  the I/Q ring and not from the latest block (ADR-0002, as amended).
