# 35 - The survey's controls behind a gate

Status: resolved

## What to build

What ticket 25 left open. The survey's commands were carried out inside the serve
loop's file, where no check could ask for one, and only five of the fourteen
asked whether the Survey was the screen that is up.

## Comments

Done in 0.95.6: `src/runtime/survey_controls.c`, checked in
`check-survey-handoff`.

- `sweep`, `select candidate`, `survey ask` and `survey watch` are refused from
  any other screen, with the reason. A sweep started from the Scope borrowed the
  receiver and was never stepped.
- Saving, naming a site or an antenna, and stopping act from anywhere. Stopping
  nothing is not a refusal; it was one for `sweep stop` while a pass was asking
  again.
- A pass or a sweep is not stopped under an open calibration: its claim is not
  the newest then, so it could not be given back and would stay on the stack.
- The calibration's and the settings' commands stay in `viewer_session.c`.
