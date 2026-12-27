# 45 - Colours that carried something

Status: resolved, 2026-12-27
Raised 2026-12-27, comparing the browser with the window before the window goes
(ADR-0027). The window has it; the browser does not.

The window shades each allocation behind a survey, and colours a constellation's
points by the bit they were read as. The browser draws one plain background,
and its LTE, TETRA and FM constellations in one colour (GSM's has two).

## Comments

2026-12-27, 0.71.0: The allocations are shaded, from the band plan and for a capture too.

The constellations were left in one colour, because the window's colours carried
nothing the position does not: LTE's bit is the sign of I
(`lte_dsp.c`, `element_bit`), TETRA's told one of the four phase steps from the
other three, and FM's never had any.
