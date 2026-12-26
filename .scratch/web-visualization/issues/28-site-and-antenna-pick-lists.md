# 28 - Pick-lists for site and antenna in the Survey

Status: ready-for-agent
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

- [ ] Remembered sites and antennas can be picked, and a new one still typed.
- [ ] A name added in the browser appears in the list without a reload.
- [ ] Names are escaped, since they are free text.

## Comments
