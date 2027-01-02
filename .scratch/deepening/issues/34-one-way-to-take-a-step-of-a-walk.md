# 34 - One way to take a step of a walk

Status: resolved

## What to build

Extends ticket 21. The survey, the LTE, FM and GSM scans, the search for a
reference and the scripted sweep each tuned for themselves and told their session
the time it arrived. Three of the six told it the time from before the move, so
the settle that throws away the last step's samples was already running, or over.

The serve loop counted from its own start and everything else from
`monotonic_seconds()`, which is why the three could not simply read the clock.

## Comments

Done in 0.95.5: `receiver_walk()` in `receiver_borrow.c`, and one clock. What the
page is sent still counts from the start of the session.

- `check-survey-installation` and `check-lte-whose` have a tuner that takes a
  tenth of a second. Both failed by exactly that.
- **On the B210 it changes next to nothing**: a step of a sweep of band II is a
  4 ms move, and 13 of them took 0.20 to 0.23 s each before and after. A move
  that leaves the band took 106 ms. Not tried on an RTL-SDR, where every retune
  has been measured at about a tenth of a second.
- Giving SIB1's borrowed rate back stays with whoever begins a walk. It is done
  once, and its failure is not a refused step.
- Trying the next step after a refusal stays with the sessions. They do not
  answer one in the same way.
- **My first version of the new test deleted the operator's configuration.** It
  ran before `main()` had named a scratch directory, and the suite's `begin()`
  removes the file it finds. Restored from a copy made that afternoon. That
  suite and `check-settings-apply` now stop if the directory has not been named.
- `--decode` passed seconds since its own start until 0.95.9. It is the one clock
  there too now.
