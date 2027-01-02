# 38 - A walk ends from its view's row

Status: resolved

## What to build

Two lists of the walks were kept by hand, one for Stop and one for a calibration.
The LTE scan was in only the first: under a calibration it held its claim, stood
still, and went on by itself when the LTE tab was shown again. Seen on the B210
on 2027-01-02. Ticket 23 had fixed the same for FM alone.

A column in the decode view table says how the walk ends, and both ask it.

## Comments

Done in 0.99.2. `decode_view_stop_walks()` and `decode_view_interrupt_walks()`.

- They are two because FM and LTE end differently: what a stopped scan found
  stays listed, and a calibration also takes what was borrowed between walks.
- An interrupted LTE scan stays ended, as a stopped one does. FM's begins again.
- `check-scripted-runs` ends each of the five both ways. With LTE's cell emptied,
  two of its checks fail.
