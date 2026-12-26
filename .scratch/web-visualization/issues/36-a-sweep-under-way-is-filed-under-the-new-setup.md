# 36 - A sweep under way is filed under the new setup

Status: needs-triage
Raised 2026-12-26, from the review of ticket 32. Found by reading, not
reproduced.

Changing the site or antenna during a watch neither restarts nor discards the
sweep in progress. When it ends it is folded into the history of the setup in
hand, so steps heard through the old antenna are filed under the new one,
which ADR-0022 exists to prevent. A confirmation pass does the same with its
remaining targets, and a change of site may also change the PPM partway.

Before ticket 32 the whole sweep went to the old setup's file, which was wrong
in the other direction. Restarting the sweep on a change looks right; it needs
the caller's clock, which `survey_commit_installation()` is not given.

## Comments
