# 02 - The debug log and some documents name a GSM mast

Status: ready-for-agent

`src/runtime/gsm_runtime.c` logs `gsm-bcch mcc %d mnc %d lac %d ci %d` for each
broadcast read. The location area code and cell identity together name a mast,
and a debug log is the first thing asked for when something goes wrong, so it
gets pasted. ADR-0033 withholds them from the log in every technology. The 5G
scan's lines already leave them out.

## What to do

Log the operator and that the message was read, without `lac` and `ci`.
`--decode` still prints them: it is a report on one cell.

Take the location area codes and cell identities of every GSM cell but
`gsm_arfcn_69.bin`'s out of `AGENTS.md` and
`.scratch/deepening/issues/08-band-scan-state-into-its-struct.md`, and look for
more. That does not take them out of git's history. Rewriting it is the
owner's decision and not part of this ticket.

## Checks

A run over `gsm_arfcn_69.bin` with `--debug-log` has a `gsm-bcch` line and
neither number in it.
