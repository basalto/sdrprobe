# 10 - Traffic that read as a tone

Status: resolved

## What was seen

On the B210, ARFCN 9 read about +71 ppm in some blocks and 0 in the others. A
calibration usually threw those out. Two drift re-checks of a live run did not,
and said the receiver had drifted by +71 and +65 ppm.

## What it was

Four recordings of 8 s, 492 blocks. **The tone was there and clean in all but
one of them**, and the detector took another moment instead.

It slid its window over the whole 2 MHz and kept the one most like a tone whose
mean frequency was within 50 kHz of the FCCH's. ARFCN 4, 6, 8 and 10 carry
traffic that comes and goes 7 to 15 dB above channel 9. With those up, the
window holding the tone averaged out somewhere else and was passed over, and
some window of traffic averaged out in reach. 0.70.1 had narrowed how the
frequency was read and not how the moment was chosen.

| ARFCN | | blocks with a tone, of 123 | |
|---|---|---|---|
| | | before | after |
| 7 | a broadcast carrier | 0 to 7 | 123 |
| 8 | traffic | 81 to 114 | 0 |
| 9 | a broadcast carrier | 4 to 66, up to +97 ppm | 122 or 123, within 0.06 ppm |

How often it showed depended on the traffic, which is why it came and went.

## What was done

`gsm_fcch_detect()` filters the tone's own channel out first, and chooses, judges
and reads there. The confidence is how much of the channel is one line.
`check-gsm-dsp` has it planted and on air.

The filter has to be steep. A first one let the next channel's tone through
where the crystal is well out: in `gsm_arfcn_73.bin` 73's read 0.89 on ARFCN 72.
With the one used it reads 0.37.

On the B210, `--calibrate gsm --arfcn 9` for 12 s, old and new in turn: the old
locked in none of four, on 9 to 25 readings with up to 7 of them over 3 ppm out;
the new in all four, on 122 or 123 with none. Fourteen drift re-checks in a row
read 0.00 ppm.

The GSM decode gains by it as well: in `gsm_arfcn_73.bin` most synchronisation
bursts that matched at 0.87 to 0.90 now match at 1.00, and it and
`gsm_arfcn_113.bin` each read one more broadcast message.

## What is left

It hears weaker tones, so a GSM scan marks channels it used to miss. With an
RTL-SDR one of them can be its own: in `gsm_arfcn_73.bin` ARFCN 74 shows a tone
which is three times the frequency of 73's, folded back. The chart would mark it
as a cell. A synchronisation burst does not tell them apart, since 73's reads
there too. What should keep it out of Auto is that it is far weaker, where the
scan takes the loudest, and that a harmonic moves when the receiver does, which
Auto asks. Neither was tried on an RTL-SDR, and it was not seen with the B210.
