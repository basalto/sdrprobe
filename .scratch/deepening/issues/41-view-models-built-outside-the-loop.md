# 41 - View models built outside the loop

Status: resolved

## What to build

`viewer_session_run()` held every view model and gathered what LTE and 5G cannot
know of themselves inline, while WiFi's runtime said its own. Ticket 19 did the
sending and not the building.

## Comments

Done in 0.99.2: `src/server/viewer_models.{c,h}`, with `lte_view_context_from()`
and `nr_view_context_from()` beside WiFi's.

- When each is built is the same, but that the Settings, Calibration and
  GPS position models are made only when they are due and a page asks for them.
- The server's share of a core is still taken every second, whoever asks: taken
  only when asked for, the first after a gap was the mean of the gap.
- What a block is made into is still made whatever tab is open, because its charts
  go out between blocks.
