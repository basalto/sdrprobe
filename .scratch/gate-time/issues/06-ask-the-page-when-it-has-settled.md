# 06 - Ask the page when it has settled

Status: resolved, 2027-01-02

`check-web-layout` slept before each measurement, for as long as the last race
seen had needed. `settled(tab)` asks the page: the tab is up, the server is on
it, the view has drawn what it subscribes to since it was opened, its canvases
fit, and nothing has moved for three frames. Both sizes run side by side.

20 runs in a row alone passed, 18 s each. The first run beside the other suites
failed: a view opened by a key kept what it had drawn before. Since that was
mended, 10 runs beside three busy processes passed, 28 s each, and so did every gate.
Beside **six** on eight cores FM did not always name its station in the 30 s it
had then; it has 90 now, and that load was not tried again.

22 checks are one question where they were two: "its panel is up" and "the
server is on it". A page of its own for each size meant that nothing resized one
that had been used, so four tabs are now made another size at the end, and their
canvases have to follow. A canvas has two seconds to fit, as a late fit is a
fault too. The script as committed passed 20 runs in a row alone, and the gate.
