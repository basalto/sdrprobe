# 01 -- SIB2, SIB24 and the list of blocks

Status: resolved

`lte_si_message.c` reads the two blocks, and `lte_sib1_message.c` and
`nr_sib1_message.c` now go on past the band to the list of the others.

SIB2 has no length and is walked to its end. SIB24 has one. SIB3 to SIB11 have
none and are not walked, so a SIB24 behind one of them in the same message is
not read. The three cells here that send it give it a message of its own.

LTE lists SIB24 in either of two places, and the second is at the end of a chain
of parts added release by release (v8h0 to v12j0). Both are read.

## Compared with another encoder

36.331 and 38.331 V19.5.0 were compiled with asn1tools, and random messages
encoded by it were read by this:

| message | read | differ |
| --- | --- | --- |
| LTE system information, nine mixtures of blocks | 4500 | 0 |
| LTE SIB1, the second list included | 1500 | 0 |
| 5G SIB1 | 1500 | 0 |

A TDD cell's `srs-MaxUpPts` had been given a bit it does not have. That was
found by reading the definition while writing the check, before this comparison;
no recording here is of a TDD cell. Four of the encoder's messages are in
`check-lte-si-message` and `check-lte-sib1-message`.

The comparison needs a download, so it is not part of the gate.
