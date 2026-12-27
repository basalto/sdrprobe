# 49 - Small differences from the window

Status: ready-for-agent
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
