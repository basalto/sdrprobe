# 44 - Drag over a chart to zoom to it

Status: resolved, 2026-12-27
Raised 2026-12-27, comparing the browser with the window before the window goes
(ADR-0027). The window has it; the browser does not.

In the window a drag across a chart zooms to the range it covers. In the browser
a drag pans and the wheel zooms, so a chosen range takes several steps. A
modifier key or a second button would keep both.

## Comments

2026-12-27, 0.71.0: Shift and drag, on every frequency chart; Escape drops it. A plain drag still
pans. `fwShow()` is the arithmetic and `check-freq-window` covers it.
