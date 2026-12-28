# 49 - Small differences from the window

Status: resolved
Raised 2026-12-27, comparing the browser with the window before the window goes
(ADR-0027). The window has it; the browser does not.

None of these is measured as mattering. Take them one at a time, or not at all.

- Readout under the pointer: the charts of FM, ADS-B, TETRA and SRD have none.
- Survey: which candidate is selected is not marked in the chart; the counts of
  receiver-like and empty candidates; a sweep of just the zoomed range; the
  correction beside each site, and the range beside each band, in their menus.
- GSM: the sentence naming the strongest cell of a scan; channel numbers along
  the waterfall.
- ADS-B: aircraft are marked at the tuned centre, not at 1090 MHz.
- Settings: no Cancel.
- Calibration: Auto does not say which channels it passed over or why.
- Scope: which source is playing, and what the acquisition said when it failed.

Not a difference, but seen on the same pictures: a waterfall over the full range
(-120 to 6 dBFS) shows little contrast until `+` is pressed.

## Comments

2026-12-27, 0.71.0: done -- the selected candidate is marked in the chart and lit
in the list, the counts of receiver-like and empty candidates are beside the
total, and ADS-B's marks sit at 1090 MHz wherever the receiver is. The rest
stands.

2026-12-28, 0.75.0: the rest is done.

- **Readouts**: the analysis charts of FM, ADS-B, TETRA and SRD answer the
  pointer, through `drawSeriesChart` and `drawPointsChart` in
  `web/lib/scopecharts.js`, FM's two spectra through `freqchart.js`. GSM's
  constellation, not on the list above, still has none.
- **Survey**: zoomed in, the button reads "Sweep zoomed range" and keeps the
  wider sweep to go back to, unless a range was typed. A site's menu has the
  correction this receiver was given there, a band's its range.
- **GSM**: the scan's sentence, built in the view model, and ARFCNs along the
  waterfall and under the pointer.
- **Settings**: Cancel, which forgets a staged calibration too.
- **Calibration**: the channels Auto passed over, with the reason; the last
  sixteen.
- **Scope**: the source, beside the levels. When the samples stop, the page says
  why and keeps saying it after the link has gone.

Looked at on the B210 at one site: a zoomed sweep of 88 - 108 MHz and back, a
GSM scan, an Auto that passed over nine channels. The failure was a capture cut
short while it played; a receiver unplugged was not tried.

The waterfall's contrast at the full range, noted above, is as it was.
