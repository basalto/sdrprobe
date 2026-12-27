# 42 - Keyboard shortcuts in the browser

Status: resolved, 2026-12-27
Raised 2026-12-27, comparing the browser with the window before the window goes
(ADR-0027). The window has it; the browser does not.

The window walked its tabs, a chart's scale and the Survey's candidates from the
keyboard. The browser has the arrows, + and -, and 0 on a chart, and nothing
that changes tab, moves the selected candidate or asks again.

## Comments

2026-12-27, 0.71.0: 1 to 9 open the tabs, `s` Settings, `c` Calibration and `h` the help. On the
Survey `n` and `p` walk the candidates and `a` asks again: the window's Up and
Down for that are the chart's zoom here. `check-web-layout` drives them.
