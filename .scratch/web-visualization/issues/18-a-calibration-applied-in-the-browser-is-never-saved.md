# 18 - A calibration applied in the browser is never saved

Status: resolved, 2026-12-26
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

- [x] A check fails before the fix and passes after: a locked result staged and applied is on file for that receiver and site.
- [x] A hand-typed PPM is not recorded, including one equal to the suggestion.
- [x] An unlocked result is never recorded.
- [x] An FCCH-backed apply leaves the same drift and health state as the window.
- [x] The page reports "saved for this receiver and site" or "this run only".

## Comments

**2026-12-26, implemented.** `calibrate stage` stages a stable lock with where
it came from (`struct calibration_lock`), and `apply` records it through
`calibration_lock_applied()` in `src/runtime/calibration_apply.c`, which the
window's button now calls too. `set ppm` clears that provenance.
`check-settings-apply` reads the configuration back off disk; with the lock
branch disabled it fails, with it the suite passes.

Four more faults stood between the browser and a saved calibration, and none
was in this ticket:

- **Opening Settings discarded the staged suggestion.** `view settings` seeds
  the panel from what is applied, so staging on one tab and applying on the
  other applied nothing.
- **The page could never show a lock.** The view model was handed the serve
  loop's clock and `cal.started_at` is on the monotonic one, so the gate read
  `too-soon` for ever. The window passed `GetTime()` and had the same fault.
- **The overlays never closed.** After a visit to Calibration the server
  stayed on it, which stopped every decode view and the drift re-check.
  Leaving for a tab closes them now, and `check-web-layout` asserts it.
- **The correction was filed at the site the program started at**, because the
  survey's site field writes the configuration and not the installation. It is
  brought up to date before filing, and the survey's history reloaded with
  it. A site changed between staging and Apply is not filed at all. Ticket 32
  has the rest of that fault.

The window changed with it: its Apply PPM now files under the site in hand,
its status line says whether the correction was saved, and a typed PPM starts
a running measurement's residuals over. The page's headline shows the
suggested correction, where it showed the residual with the opposite sign.

Staging an unlocked result is refused, as the window's Apply PPM is.

Verified on air the same evening, on the B210 against ARFCN 113: locked,
staged, applied, "-4 PPM saved for this receiver and site", and the line in
the configuration. That run also found ticket 34.

First use found that staging looked like a button that did nothing. The
Calibration page now says what is staged and where to apply it, and the page
shows why a command was refused or not sent; it had been discarding both.
