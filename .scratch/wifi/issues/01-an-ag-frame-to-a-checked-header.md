# 01 - An 802.11a/g frame, from samples to a checked header

Status: resolved

Read the `dsp-validation` skill first.

## What to do

- A WiFi module in `tech/`: find the short training sequence, take the coarse
  and fine frequency offset, place the symbols on the long one, estimate the
  channel, follow the phase on the four pilots, demap, deinterleave, Viterbi,
  descramble. All eight rates.
- It runs at 20 MS/s, 64 samples to a symbol's transform. Refuse another rate.
- The signal field gives rate and length. **It has one parity bit, so half of
  all noise passes it**: nothing is reported on its word alone.
- The Decoder side, in a file of its own: the 32-bit check sequence, frame
  control, duration, addresses (one to four by kind), sequence number, and the
  QoS field. From beacons and probe responses: network name, channel, interval,
  country, security, load, supported rates. From a probe request: the name.
- Every length in those is somebody else's. Bound each against the frame.
- Newer formats: tell n, ac and ax apart by the symbols after the signal field,
  and log one only when that format's own check passes (HT-SIG, VHT-SIG-A and
  HE-SIG-A each have one). Otherwise it is a failed frame.
- **A network's channel is what its beacon says, not where it was heard.** At
  2.4 GHz a strong one is readable from the next channel.
- A probe that walks a recording stage by stage, `make probe-wifi`. Names and
  addresses only with a flag that asks.

## Checks

- **The worked example in the standard's annex** (802.11-2020 annex I): a
  message, and the samples it becomes. It is the one test this code did not also
  write, so it comes before any round trip.
- Synthetic frames: each rate, a frequency offset of 20 ppm each way, multipath
  within the guard interval, and the level at which each rate stops.
- A bad check sequence, a cut frame, element lengths past the end.
- Noise alone, for long enough to say how often a frame is invented.
- A short local recording whose sidecar holds what it must read.
  `check-pipelines` compares it and prints none of it.

## Comments

**2027-01-02.** `src/tech/wifi_ofdm.c` and `wifi_frame.c`, fed by
`wifi_stream.c`. Measured with an independent sender (`tests/wifi_tx.h`), 20
frames of 120 octets at each level:

| Mb/s | 6 | 9 | 12 | 18 | 24 | 36 | 48 | 54 |
|---|---|---|---|---|---|---|---|---|
| dB over the noise for 3 frames in 4 | 3 | 4 | 6 | 8 | 10 | 13 | 17 | 18 |

- **The annex's packet is not scrambled from the seed its text names.** Its
  samples need all ones, and with that the sender meets every one of the 881 to
  0.0005. With 1011101 it is 0.35 out. Its printed check sequence is the known
  mistake too: 67 33 21 b6 passes.
- **30 s of noise opened nothing**, so the rate of invented frames is only a
  bound. Nothing is shown before a 32-bit check passes.
- On air, channels 1, 6 and 11, 2 s each: 557 frames read. Of 28 networks the
  computer's own WiFi card heard 18, and agrees on the channel, the name and the
  security of all 18.
- The recording is `testfiles/wifi_ch11.bin`, 0.4 s, and not in git.
  `check-pipelines` reads it from ticket 05 on, when a report can.

2027-01-02. The duration in a frame's header is no longer kept: nothing used it.
