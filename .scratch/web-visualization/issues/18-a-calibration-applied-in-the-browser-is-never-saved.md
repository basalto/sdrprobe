# 18 - A calibration applied in the browser is never saved

Status: ready-for-agent
Raised 2026-12-26, comparing the window's controls with the browser's.

## The fault

The Calibration tab stages the suggestion (`set ppm`) and the Settings tab
applies it (`apply`). That reaches `settings_apply()`
(`src/runtime/settings_runtime.c`), which changes the correction in force and
never calls `installation_record_ppm()` / `installation_commit()`. Only the
window's Apply button, the startup form and `app_main.c` do. So a correction
measured and applied in a browser is lost at the next start, with nothing
saying so. Found by reading; reproduce it with a failing check first.

`settings_apply()` also clears `cal.gsm_valid` for a PPM that differs from the
recorded one, so a browser calibration cannot turn the health indicator green
or enable the drift re-check.

## Decided

- Two steps stay: stage, then Apply. No one-click apply.
- When the applied PPM came from a **locked** calibration, Apply also records
  it for this receiver and site (ADR-0018), as the window does.
- A **hand-typed** PPM stays run-only in both frontends. It is not a
  measurement.
- The page says which of the two happened.

The decision that a staged value came from a lock needs a name and a check.
Matching on the number alone would file a typed value that happens to equal
the suggestion. The window's post-apply work (LTE/GSM validity, residual reset,
log line) sits in `gui/overlay_calibration.c`, so it has to move to
`src/runtime/` and be shared rather than copied.

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [ ] A check fails before the fix and passes after: a locked result staged and applied is on file for that receiver and site.
- [ ] A hand-typed PPM is not recorded, including one equal to the suggestion.
- [ ] An unlocked result is never recorded.
- [ ] An FCCH-backed apply leaves the same drift and health state as the window.
- [ ] The page reports "saved for this receiver and site" or "this run only".

## Comments
