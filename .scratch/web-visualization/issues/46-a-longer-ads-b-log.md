# 46 - A longer ADS-B log

Status: resolved, 2026-12-27
Raised 2026-12-27, comparing the browser with the window before the window goes
(ADR-0027). The window has it; the browser does not.

The window's log holds 256 rows and the browser is sent 48. A busy sky pushes a
frame out of the browser within seconds. Sending more rows with every update
costs bandwidth, so consider sending only what is new.

## Comments

2026-12-27, 0.71.0: The page keeps 256 rows and the server still sends 48, so nothing more crosses
the link and a lost message still loses nothing (`web/lib/log.js`,
`check-page-data`). The selection follows its row now; it was an index, and slid
to another aircraft with each new message.
