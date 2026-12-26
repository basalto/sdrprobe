# 37 - An unclaimed --ppm can reach the file

Status: resolved, 2026-12-26
Raised 2026-12-26, from the review of ticket 32. Found by reading; reproduced
by `check-installation`.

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

**Resolved 2026-12-26.** An unclaimed value is not recorded at all.
`installation_take_ppm()` replaces `installation_records_ppm()`: it records
when claimed and otherwise leaves the installation alone. With the old
behaviour put back, `check-installation` reads 0 for home where 32 was
measured, after a commit for another site.

`survey_reading_clock()` was wrong too, and is right now. It read the flag as
the crystal's error, so `--ppm 0` on a calibrated receiver gave an error of 0
and every coherence verdict was refused. That is the uncorrected sweep the
flag exists for. It now reads the stored measurement, with 0 applied.

The other way round costs something: `--ppm 34` on a receiver with no
calibration on file used to be taken as the crystal's error, and now there is
none, so no verdict is given. Claiming it is how to say it was measured.

Recording the value also used to hide the note about a legacy one, for a
receiver with an identity. `installation_mentions_legacy()` keeps it hidden
there: the note suggests `--claim-calibration`, which with a `--ppm` would
store that number and drop the legacy one.

Run live against the B210 on a copy of the configuration, `--ppm 7` reports
that the receiver stays calibrated at -5 and leaves the file unchanged. The
sequence with a second site is covered by the check, not run on air.

A `--ppm` lasts until the site changes. Moving to a calibrated site already
replaced it; coming back now restores the measurement there too, where it used
to find the flag's number.

Not covered by a check: that `app_main.c` calls these two functions, and
`survey_reading_clock()` itself, which was read rather than run. Its input is
checked.
