# 32 - Changing site leaves the installation behind

Status: needs-triage
Raised 2026-12-26, from ticket 18. Found by reading, not reproduced.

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
