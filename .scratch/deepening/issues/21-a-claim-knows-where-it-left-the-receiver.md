# 21 - A claim knows where it left the receiver

Status: resolved

## What to build

Extends ticket 01. Who holds the receiver is the lease's. Whether somebody has
moved it since, and whether its owner is partway through something, were each
owner's own business:

- SIB1's borrowing and both 5G looks kept a copy of where they had tuned, and
  compared it themselves.
- The drift re-check had a list of the scans it must not cut in two. Ticket
  `web-visualization/50` was that list not being there, and a new scan had to be
  remembered in it.

A claim records where its owner put the receiver, answers "moved?", and can be
asked whether its owner is busy.

## What it is not

What to do about a receiver that was moved. That differs: a 5G scan ends, a SIB1
read keeps the new place and gives back only the rate, a followed cell waits.

## Comments

Done in 0.94.1. `receiver_moved()`, `receiver_busy()` and `receiver_tune_held()`
are in `receiver_borrow.c`, the rule in `receiver_lease.h`.

- **Busy is a question and not a flag.** Borrowing takes the function to ask, or
  NULL, so a new borrower does not compile until it has said. One added to a view
  that already has its claim still has to be put in that view's answer. There is
  nothing for the end of a scan to forget to clear. `check-scripted-runs` begins
  and ends six walks and asks.
- **Two faults of the 5G scan went with it**, both in `check-nr-view`. A scan
  stopped before it had noticed a hand tuning took the receiver back from it.
  And one made between two looks was never noticed: the scan went on over it,
  which a live run showed.
- A hand tuning made before a 5G scan now also stands when the scan is stopped
  before its first look, or cannot tune for it.
- An LTE scan is refused, with the reason, when the receiver is not at LTE's
  rate. The view has no claim then, so the re-check would not have waited for it,
  and it could find nothing.
- Only an owner that tunes through its claim can ask whether it was moved. The
  LTE, GSM and FM scans and the survey do not, and nothing asks them.
- `lte_sib1_give_back()` still has to be called by whoever wants the receiver
  next. Giving the rate back is something to do, not a fact.
- On the B210, with the re-check made to come every 12 s and given a reference
  by hand: it waited for an FM, a GSM, an LTE and a 5G scan and for a sweep,
  ran after each, and put each view back where it was, its rate included. SIB1
  was read at the wider rate, which was given back.
