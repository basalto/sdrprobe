# 27 - One scripted run to a command line

Status: resolved

## What to build

Which scripted runs exclude each other was a set of refusals in pairs, and the
dispatcher took the first it met. Parsing settles on one, `options.run`, and a
second is refused by name.

## Comments

Done in 0.95.0: `settle_run()` in `options.c`, and `run_headless()` switches on
its answer.

- **Two pairs got through before**, both over a capture, where a survey needs no
  range: `--survey` with `--calibrate` and with `--lte-chain`. The survey was not
  done and nothing said so. A line that parsed is refused now, which is why this
  is MINOR (ADR-0016).
- The other pairs were refused with the usage text and no reason. They say
  "--decode and --survey are each a run of their own; ask for one".
- A run asked for without `headless` says that it needs it.
- A refusal with a reason no longer prints the usage text after it. That covers
  `--serve-bind` and `--serve-token`, whose field this shares.
- A recording is not a run of its own: it goes beside a decode, and beside the
  others as before. `--nr-scan` still refuses one.
