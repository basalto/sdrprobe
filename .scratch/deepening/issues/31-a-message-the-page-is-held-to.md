# 31 - A state message the page is held to

Status: resolved

## What to build

A field goes through a model, its builder, a line of `viewer_message.c` and a
view, and nothing tied the last two together. `check-page-contract` reads both
files and fails on a field read and never sent, or sent and never read.

## Comments

Done in 0.95.2. What it found:

- **TETRA's count of fixed symbols** was measured and checked and never sent, so
  the caption under its chart never had it.
- **Whether two references agree was decided in the page**, at 2 ppm, where Auto
  uses 4. The sentence comes from the program now, with Auto's number.
- LTE's amber heading was worked out again in the page beside a field that
  already said so.
- Thirteen fields nobody read are no longer sent.

It goes by the name a view gives its message, so a view that draws two messages
has to call them different things. Only top-level names are checked that way
round; one inside a list is checked for being read by somebody.
