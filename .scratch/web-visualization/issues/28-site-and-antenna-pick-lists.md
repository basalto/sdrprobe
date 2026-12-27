# 28 - Pick-lists for site and antenna in the Survey

Status: resolved, 2026-12-27
Raised 2026-12-26, comparing the window's controls with the browser's.

## The gap

The window offers the sites and antennas already remembered
(`config_remember_site()`, `config_remember_antenna()`). The browser has only
free-text fields, and one place spelled two ways becomes two places whose
sweeps can never be compared.

Send the two lists and offer them on the existing fields, which must still
accept a new name.

Common to every web ticket: a change to the command vocabulary extends
`check-viewer-command`, a change to a State update extends `check-viewer-link`,
and a panel change is looked at in a browser and covered by `check-web-layout`.
The `web-view` skill has the house rules. A runtime function the server calls
may not live in `src/gui/` (ADR-0028).

## Acceptance criteria

- [x] Remembered sites and antennas can be picked, and a new one still typed.
- [x] A name added in the browser appears in the list without a reload.
- [x] Names are escaped, since they are free text.

## Comments

**2026-12-27, resolved.** `survey_state` carries the remembered sites and antennas and the pair in force.
Beside each field is a small menu of the names used before, most recent first.

**A menu and not a `datalist`.** A datalist offers only what matches the text
already in the field, and the field now starts with the name in force, so it
would have offered that one name. The fields were empty before, which asked for
a name the program already had.

A field commits when it is left or Enter is pressed, as the window's does. The
menu is built as option elements, never as markup, and the check offers it a
name that is an `<img>` tag.
