# 04 — SystemInformationBlockType1, and what it says

Status: resolved
Blocked by: 03

The ASN.1 unaligned packed encoding of 36.331, far enough to report what the
GSM side already reports: the PLMN list (MCC and MNC), the tracking area code,
the cell identity, whether the cell is barred, and the SI window length.

Unlike every message in this repository so far, the layout is not fixed.
Optional fields are preceded by a presence bit, sequences by a length
determined by their bounds, and integers are packed to the width their range
requires rather than to a byte. A reader that assumes byte alignment gets the
first field right and everything after it wrong.

## What must be checkable

- The bit reader itself: constrained integers at several ranges, optional
  presence, sequence-of lengths. Those are the primitives and they are where
  the alignment assumption would hide.
- A fixed SIB1 vector decoding to a known PLMN and cell identity.
- **The live cell.** MCC 268 is Portugal and the GSM side already reads it
  from a different technology on a different band. Two independent
  technologies agreeing on the country code is the corroboration that a
  round trip cannot give (`dsp-validation`).

## Comments

**2026-09-05 — wontfix.** Blocked by 03, which is blocked by the receiver: the
cell is 50 resource blocks and 1.92 MS/s sees six of them, so the control
message that locates SIB1 cannot be assembled. The spec carries the
measurement.

The ASN.1 unaligned packed encoding this ticket is about is worth keeping in
mind independently of SIB1 -- it is how every RRC message is encoded, so a bit
reader for constrained integers, optional presence and sequence-of lengths
would not be wasted if that ever becomes reachable. But there is nothing to
decode today and a decoder with no input is not worth checking.

**2026-12-28 -- reopened**, with two changes. The live cell is pinned by MCC
and MNC only, for the reason in the spec. The fixed vector must not be a real
message with the numbers left in: build one by hand from 36.331 with invented
values. The SI window length is dropped, since no other block is being read.

The operator list can hold up to six, and an operator after the first may omit
its country code, which then means the one before it. A reader that takes the
first and stops would never notice.

**2026-12-28 -- resolved.** `src/tech/lte_sib1_message.{c,h}` and
`check-lte-sib1-message`. The recorded cell reads **MCC 268, MNC 01, not barred,
band 20**.

- **The band was not asked for and is the best evidence there is.** It sits
  after the operators, the tracking area code and the cell identity, and it is
  the band 806 MHz is in. A reader that lost a bit on the way would have had
  one chance in sixty-four of saying so.
- The scratch script's reader, which shares no code with this one, gives the
  same tracking area code and cell identity. That was compared without
  printing either.
- The check's messages are written out by hand, on the networks set aside for
  tests: one plain, and one with six operators, three of them leaving out their
  country, and every optional field. Cut short at any bit, it is refused.
- Reading stops at the band. The scheduling of the other blocks follows and
  nothing here reads them.

`make probe-lte-sib1` prints the operator, and the other two numbers only with
`SHOW_SIB1=identity`, since its output is what gets pasted into tickets.
