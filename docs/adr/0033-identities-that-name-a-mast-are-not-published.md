# Identities that name a mast are not published

## Status

accepted; recorded 2027-01-02. The GSM debug log and some GSM documents do not
follow it yet (`.scratch/gsm-bcch/issues/02-the-log-names-a-mast.md`).

## Context and decision

A cell's broadcast says which mast it is: a tracking area code and cell
identity in LTE and 5G, a location area code and cell identity in GSM. Public
databases turn those into a position. What this receiver hears is close to it,
so they also say where its operator is. This repository is public, and a
published identity cannot be taken back.

The same numbers are what a person at the receiver wants to see. So the rule is
about where they go and not whether they are read:

- **Never committed from a live cell**, in any technology: not in a ticket, a
  document, a check's output, or a picture of a view that shows them.
- **Withheld from a list of a band's cells and from the debug log**, because
  both get pasted. `--lte-scan` and `--nr-scan` give the band and operators.
- **Printed by a probe only when asked**, with `SHOW_SIB1=identity`.
- **Shown in the browser, and printed by a report on one cell** that somebody
  chose, `--decode` or `--lte-chain`.

The physical cell identity, the operator and the channel are not covered: many
cells share each of them.

**One exception is kept**: the GSM cell in `gsm_arfcn_69.bin`, which checks
compare by value. It was recorded at another site and cannot be heard from this
one. Other GSM identities were committed before this rule. They are not
exceptions: they come out of the files, though the history keeps them.

## Considered options

- **Withhold them everywhere unless a flag asks** -- safer, but it breaks the
  format of reports that scripts read (ADR-0016), and hides the answer from
  somebody who named the cell.
- **LTE and 5G only** -- rejected: GSM's name a mast just as well.
- **Keep no rule and rely on care** -- rejected: it takes one paste.

## Consequences

- A one-cell report is not safe to paste as it is.
- A capture's sidecar may hold the numbers a check needs, since captures are
  not in git. The check compares them and prints none.
- A new decoder that reads such an identity has to sort its outputs by this
  rule from the start.

## Amendment, 2027-01-02 -- the receiver's own position

A receiver with a GPS knows its position outright, where a mast's identity only
implies it. The program used to read it and throw it away, because a page can
be served to other machines. The GPS view may now show it, under this rule,
stricter in two places:

- **Hidden until somebody at a page asks**, and hidden again on a reload. A
  mast's identity is shown as soon as it is read.
- **Sent only to the page that asked.** Any page may ask, one on another
  machine included: the token that let it in already lets it move the receiver.
- **Never in the debug log, in any report, or in a file the program writes.**
  There is no flag for it.
- **Never committed**: a picture of the view with the position shown counts.
  Checks use an invented one.

Two alternatives were turned down. Showing it only on loopback would refuse the
operator's own phone. Never showing it would hide from the operator something
they have a plain use for.

## Amendment, 2027-01-02 -- WiFi names and addresses

Not built yet (`.scratch/wifi/`). An access point's address names a place as a
mast's identity does, in public databases of the same kind, and its network's
name often does too. A device's address is another matter: it follows a person,
and the names a device asks for can say where they live or work. The people are
mostly neighbours who have not been asked.

- **Shown in full in the browser, always**, devices' included, to any page let
  in. The operator chose this over a label for each device, over full addresses
  for their own network only, and over a button as for the receiver's position.
- **Saved only by a button**, as headers in a pcap file under `captures/`. The
  contents of a data frame are never kept, so there are none to save.
- **Left out of every scripted report unless a flag asks**, a report on one
  channel included. That is stricter than for one cell.
- **Never in the debug log.**
- **Never committed**: no name, address, picture, pcap or recording of a live
  network. Checks use invented ones, and a local recording whose expected
  answers stay in its sidecar.

The cost is that the tab is not safe to show to others or to photograph, and
that a page served to another machine shows it there.
