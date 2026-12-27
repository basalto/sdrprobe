# Raw-I/Q rendering seam for sdrprobe

## Status

accepted; amended 2026-12-27 by ADR-0029

## Context and decision

`sdrprobe`'s rendering layer — the `sdrgui` visual components and the widgets
it composes — receives **raw centered complex I/Q** (and the spectra/magnitudes
derived from it), not a pre-reduced magnitude-only frame. Keeping the complex
samples available to the view layer is what lets the spectrum (FFT) and I/Q
scatter views exist at all.

## Considered options

- **A narrow magnitude-only rendering interface** (per-bin peak magnitudes only)
  — rejected: it discards the phase and complex information the spectrum and
  I/Q scatter views require.

## Consequences

- The seam is deliberately wide: raw samples cross it, and the view layer owns
  its own FFT and scatter reductions rather than consuming a reduced frame.
- In exchange, the visualizer can offer views a magnitude-only interface could
  not express.

## Amendment, 2026-12-27 -- the components are the browser's

The desktop window and its `sdrgui` components are gone (ADR-0029). The
complex samples still reach whatever builds a view model, which is what the
scatter and the spectrum need; what crosses the Viewer link is derived from
them (ADR-0027), and raw I/Q is not.
