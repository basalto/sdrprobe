# 46 - A longer ADS-B log

Status: ready-for-agent
Raised 2026-12-27, comparing the browser with the window before the window goes
(ADR-0027). The window has it; the browser does not.

The window's log holds 256 rows and the browser is sent 48. A busy sky pushes a
frame out of the browser within seconds. Sending more rows with every update
costs bandwidth, so consider sending only what is new.

## Comments
