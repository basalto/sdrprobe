# 32 - Changing site leaves the installation behind

Status: resolved, 2026-12-26
Raised 2026-12-26, from ticket 18. Found by reading; reproduced by
`check-survey-installation`.

`survey_commit_installation()` (`src/runtime/survey_runtime.c`) writes a new
site or antenna to `app->config` and never to `app->installation`. Two things
follow, in the window and the browser alike:

- `survey_history_refresh()` loads the history by `app->installation`, so
  after a change it still reads, and a watch still writes, the file belonging
  to the old site and antenna (ADR-0022).
- The correction restored for the new site comes from `config_site_ppm()`,
  the legacy value with no receiver. ADR-0018 says that is never applied, and
  a site with a real profile gets 0 instead of it.

Ticket 18 brings the installation up to date when it files a correction, so
calibrations are not affected.

## Comments

**2026-12-26, implemented.** `survey_commit_installation()` moves the
installation with the configuration, reloads the history that setup has, and
restores the correction from `installation_ppm()`. It is in
`src/runtime/survey_installation.c` now, so `check-survey-installation` can
drive it and read the files back; before the fix a watch at the new site wrote
the old site's file.

What follows from ADR-0018, and is a change in behaviour:

- With no profile for this receiver at the new site the correction in force
  stays, where it used to be set to 0. The status line says so, unless the one
  in force is 0.
- A legacy value naming no receiver is not applied, and the status line says
  it is there. The Calibration overlay's Claim button now offers the new
  site's.
- Changing only the antenna no longer touches the correction. It used to
  replace the one in force with the site's legacy value, usually 0.
- A receiver that refuses the correction says why; it was silent.

Ticket 18's own catching-up in `calibration_apply.c` had nothing left to do and
is removed. Not verified on air: the check uses a stand-in for the retune.

The startup form reloads the survey's fields and history too. It left them at
the old site, so the next edit in the survey moved everything back.

At a site where this receiver has no profile the coherence verdicts are
withheld, as they are on a fresh start there: nothing on file says what the
crystal error is.

Left alone: restoring a correction does not drop a green health indicator
earned by the old one (noted in ticket 33, which owns that transition). Ticket
35 is a neighbouring fault in the startup form, 36 is a sweep under way when
the setup changes, and 37 an unclaimed `--ppm` reaching the file.
