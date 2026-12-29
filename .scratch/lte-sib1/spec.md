# LTE: whose network is this?

**Reopened 2026-12-28.** "It does not fit the receiver", below, is true of an
RTL-SDR and false of the B210. The section after this one is the current plan;
the rest is how it was closed, kept as it was written.

## It fits the B210

`does it fit the receiver` was skipped once and cost tickets 01 and 02 their
consumer, so it was measured before anything was planned. EARFCN 6300
(806 MHz), 50 resource blocks and two antenna ports by its own Master
Information Block, recorded through this program:

```sh
./sdrprobe headless --driver soapy --frequency 806M --sample-rate 15360000 \
    --gain 45 --technology raw --record-seconds 1
/usr/bin/python3 .scratch/lte-sib1/premise.py captures/<file>.bin <pci>
```

| gain index | rms, of 32767 | timing jumps | reference signals, by 5 blocks | control format indicator |
| --- | --- | --- | --- | --- |
| 76 (`max`) | 15149, railed | 0 of 398 half-frames | 6.7 to 9.7 dB | mean score 0.950 |
| 60 | 1968 | 0 of 198 | 6.7 to 12.8 dB | 0.943 |
| 45 | 351 | 0 of 198 | 6.6 to 12.1 dB | 0.962 |

- **No samples are lost.** The primary sequence lands where it should in every
  half-frame. It drifts 110 samples in two seconds, 3.6 ppm, which is the
  crystal: the correction moves the tuning and not the sample clock. Over one
  block that is half a sample.
- **The whole width is there**, level to about 3 dB from edge to edge.
- **The control format indicator decodes.** Its sixteen symbols are spread over
  the whole band, so it is the first thing read here that 1.92 MS/s could not
  have. The score is agreement with the best of three codewords, 1 being exact.
- **The decibels are not a signal-to-noise ratio.** They do not move with 31
  steps of gain, so the noise in them is not the receiver's. The estimator
  interpolates between references 90 kHz apart and this channel is dispersive
  (1.3 us of spread), so its own error is probably what is being read. RS-SINR
  from the shipping chain is 28 dB on the same cell.

**And the message reads.** A throwaway decode of the gain 45 recording passed
CRC-24A on 50 of 50 opportunities and says MCC 268, MNC 01; ticket 03 has the
controls and what it leaves unproven.

EARFCN 6200, which the closed version was built on, gave no cell in 117 blocks
that day. 6300 replaces it.

## What was decided

- **Scope is what GSM already does**: for the tuned cell, the operators, the
  tracking area code, the LTE cell identity and whether it is barred, headless
  and in the LTE view. Every operator listed is shown. Nothing that fails its
  CRC is reported. No other System Information Block, and the primary cell only.
- **The rate is borrowed after the Master Information Block and given back**
  (ADR-0030).
- **Only the operator is committed.** This repository is public, and an LTE
  cell identity names one mast that anyone can look up. Checks, tickets and
  documents carry MCC and MNC; the tracking area code and cell identity are
  compared with fields in the capture's sidecar, which is gitignored. The
  program itself shows everything.
- **Two things corroborate an answer that share no code with it**: MCC 268,
  which GSM reads from another technology on another band, and the operator the
  band plan gives 801-811 MHz, which is Vodafone.

## Order

03, its scratch decode first, then 04, 05, 06, 07, 08. The capture 05 commits to
is cut from the recording that scratch decode reads, so keep that recording.

The LTE side finds a cell and reads its Master Information Block: bandwidth,
acknowledgement channel, antenna ports, frame number. It never learns **whose
cell it is**.

GSM took this step already. `gsm_bcch.c` goes past the synchronisation burst
to a System Information message and reports MCC 268, MNC 03, LAC 4010, cell
5131 -- the operator, the area, the identity. LTE stops one layer short of the
same thing, and System Information Block 1 is where it lives: the PLMN list
(MCC and MNC), the tracking area code, the cell identity, and whether the cell
is barred.

## Why this rather than a new technology

A survey of 24-1766 MHz at this site, re-measured where it mattered:

- **AIS** absent at a 3 s dwell on 161.5-162.5; **433 and 868 ISM** absent at
  5 s; **ACARS and VDL2** have no candidates on their channels.
- **DAB+** was measured absent by folding at its 96 ms frame (1.4 times its
  floor). **DVB-T** fails the receiver at 8 MHz, permanently. **5G NR on n28**
  was measured at 30 kHz spacing, so its synchronisation block is 3.81 MHz and
  does not fit either.
- **VHF airband** is the strongest real non-broadcast signal here -- 120.006
  MHz, prominence 39.1, confirmed -- and it is AM voice. A demodulator, not a
  decoder.
- **TETRA** is present, fits comfortably and would reuse the GMSK machinery.
  It is emergency-services spectrum and that question belongs to whoever owns
  the receiver, answered before code rather than after.

What is left is the cell that is already decoding. The live band 20 carrier
gave 168 messages in 175 blocks, so the chain underneath this is solid enough
to build on, and none of it needs a new sample rate: LTE already runs on its
own grid at 1.92 MS/s (ADR-0014).

It is also the least private thing on the air. A cell broadcasts SIB1
unencrypted to every handset in range, precisely so they can decide whether to
camp on it.

## It does not fit the receiver, and this spec said it did

**2026-09-05.** The sentence above about the sample rate is wrong, and it is
the sentence the whole feature rests on.

`LTE already runs on its own grid at 1.92 MS/s` is true of the Master
Information Block and of nothing else. 1.92 MS/s is 128 subcarriers, which is
**six resource blocks, 1.08 MHz of usable grid** (ADR-0014). The MIB fits
because it is 72 subcarriers about DC, always, whatever the cell's bandwidth --
that is why the LTE chain works here at all.

The cell this was to be built on is **50 resource blocks, 9 MHz occupied**,
measured both ways:

```
$ ./sdrprobe --headless --lte-chain --earfcn 6200 --lte-chain-seconds 20
chain 1 mib ports 2 prb 50 phich normal 1/6 sfn 808 quarter 0 combining 1
$ ./sdrprobe --file testfiles/lte_b20_pci28.bin --headless \
      --technology lte --sample-rate 1920000 --decode --once
MIB  50 blocks (9.00 MHz)  PHICH normal 1/6  SFN 441  2 antenna ports
```

The control region is not central and not narrow. It occupies the first one to
three symbols **across the whole system bandwidth**, and its resource-element
groups are interleaved across every resource block on purpose, for frequency
diversity. Six blocks of fifty is twelve per cent of it, and a control channel
element is nine groups that the interleaver has scattered the length of the
band -- so not one of them can be assembled, let alone a downlink control
message decoded from it. SIB1's own resource blocks are then allocated by that
message anywhere in the fifty, commonly distributed.

Covering 9 MHz needs a sample rate above 10 MS/s. The R820T tops out near
2.4 MS/s and unreliably at 3.2. This is the same permanent failure the spec
above records for DVB-T at 8 MHz and for 5G NR's 3.81 MHz synchronisation
block, and it should have been the first thing checked rather than an
assumption inherited from the MIB.

**What would unblock it: a cell of six resource blocks**, 1.4 MHz, whose whole
bandwidth fits. Nothing else, and nothing here is known to be one:

| band | cell | bandwidth |
| --- | --- | --- |
| 20, EARFCN 6200 | PCI 28 | **50 blocks**, measured on air and on the capture |
| 8, EARFCN 3475 | PCI 330 | unknown -- 216 cells found in 219 blocks at PSS 0.9, and **not one MIB decodes**, so its bandwidth cannot be read |
| 28 | none | no LTE cell; band 28 here carries 5G NR (`probe-periodicity`) |

So the honest statement is narrower than "nothing here fits": the only cell
whose bandwidth can be read is five times too wide, and the only other LTE cell
at this site will not give up its Master Information Block. A 1.4 MHz carrier
is in any case an unusual deployment -- narrowband IoT and rural refarming
rather than a macro cell.

## The chain, and where it is unlike the MIB

The MIB is convolutional, 40 bits, and lands on fixed resource elements the
receiver can find from the synchronisation signals alone. SIB1 is none of
those things.

```
  PCFICH            how many symbols the control region occupies
  PDCCH             a downlink control message, its parity masked by SI-RNTI
  PDSCH             the resource blocks that message points at
  descramble        seeded by the cell identity and the subframe
  rate dematch      turbo, not convolutional: three streams and a filler
  turbo decode      rate 1/3 PCCC, two constituent encoders, a QPP interleaver
  CRC-24A           24 bits, and a different polynomial from the MIB's 16
  ASN.1 UPER        an unaligned packed encoding, not a fixed field layout
```

Two of those are new kinds of thing rather than bigger versions of what is
here. **Turbo coding** is iterative and soft in, soft out, where every decoder
in this repository so far has been Viterbi. **ASN.1 UPER** is a variable
layout driven by a schema, where every message so far has had fixed fields at
fixed offsets.

## What this must not become

A partial read that reports a PLMN it is not sure of. The GSM side sets the
standard here: the Fire code either passes or the message is not reported, and
`check-pipelines` pins MCC 268 MNC 03 against a real capture. SIB1 has a
24-bit CRC and there is no reason to report anything that fails it.

`testfiles/lte_b20_pci28.bin` must keep reading cell 32 under the normal
cyclic prefix in every block, whatever happens here.
