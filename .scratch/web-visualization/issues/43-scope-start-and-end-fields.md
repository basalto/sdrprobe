# 43 - The Scope can be given a start and an end

Status: resolved, 2026-12-27
Raised 2026-12-27, comparing the browser with the window before the window goes
(ADR-0027). The window has it; the browser does not.

The window's Scope header takes a centre, or the two edges of what to look at.
The browser takes a centre only.

## Comments

2026-12-27, 0.71.0: Two fields, start and end, on the Scope's spectrum. They zoom and never retune,
as the window's did.
