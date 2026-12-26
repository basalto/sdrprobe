# 37 - An unclaimed --ppm can reach the file

Status: needs-triage
Raised 2026-12-26, from the review of ticket 32. Found by reading, not
reproduced.

`app_main.c` records a `--ppm` in the in-memory installation whether or not
`--claim-calibration` was given, and only skips the commit. Any later
`installation_commit()` in that run writes every profile. So: start at home
with `--ppm 0`, then lock and apply a calibration at another site, or claim a
legacy value there, and 0 replaces the measured correction for home. That is
the loss `installation_records_ppm()` was written to stop.

Ticket 32 makes it easier to reach, because the installation now follows a
change of site. `survey_commit_installation()` avoids it by calling
`config_save()`. The fix is probably not to record an unclaimed value at all;
check what `survey_reading_clock()` then says, since it reads the profile.

## Comments
