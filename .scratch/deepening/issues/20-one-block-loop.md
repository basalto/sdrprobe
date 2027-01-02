# 20 - One block loop for every scripted run

Status: resolved

## What to build

One loop that takes a block, processes it, and knows when to stop: the source
failed, the capture ended, Ctrl-C. Each scripted run brings a step and a report,
and `run_headless()` is a dispatch.

It was written out seven times, six in `headless_run.c` and one in
`survey_report.c`, and they disagreed about what a failure means. So did what
they exited with.

## What it is not

The serve loop. `frame_advance()` says what a block advances there.

## Comments

Done in 0.94.0. `src/runtime/block_loop.{c,h}` is the loop.

- The report's worry was that what differs on purpose would turn into flags. One
  did: whether the loop processes the block, which the 5G scan, the GPS and a
  plain recording leave out. The ticks became one of 1 ms, and each run keeps
  its own clock.
- **One failure rule**: the last block is used, what was found is reported, the
  reason is on stderr once, and the run exits 1. A receiver that would not tune
  exits 1 too. Reaching the end with nothing found is still 0.

What a script can see of that, each with the old program's answer:

| run | receiver fails | receiver refuses a tuning |
|---|---|---|
| `--survey` | exited 0 | exited 0 |
| `--calibrate` | exited 1, no `calibrate-result` | exited 0, `no-tune` |
| `--lte-chain` | waited out its limit and exited 0, or 1 with no summary | exited 1, silent |
| `--lte-scan`, `--nr-scan`, `--decode` | as now | as now |

`calibrate-result` and `lte-chain-summary` have a new reason, `no-samples`.
`check-scripted-runs` holds all of it, on a made-up receiver.

- The chain's first column depends on whether the failure came with a block. Its
  old loop did not look when none had, and on a receiver that is the usual case.
- A refusal counts when the run cannot go on without that tuning. Auto's GSM scan
  still steps over one, and the LTE scan's last pass still marks that cell
  alone.
- A recording asked to last longer than the capture it is made from now ends
  with the capture, and prints its path. It never ended before.
- A confirmation pass is not run after a sweep the receiver did not finish.
- Every run over the captures, old against new: the same but for clock times and
  the two exit paths above. On the B210, both programs: GSM and GPS calibration,
  an LTE chain, LTE band 20, 5G band 28, band II with a confirmation pass, and a GSM decode
  gave the same kind of answer for the same processor time.
- Left alone: `--survey-save` after a sweep that failed still writes it, and
  still folds it into the site's history, where what was never reached counts as
  quiet.
