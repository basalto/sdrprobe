# WiFi: a tab and a decoder

The WiFi networks and devices on one channel, from the frames they send.
Decided with the operator 2027-01-02.

## Decided

- **Frames are read down to their header.** Beacons and probe responses are read
  in full, and so is the network name in a probe request. Nothing else past a
  header is, and the contents of a data frame are never shown, kept or saved.
- **Formats**: 802.11a/g (6 to 54 Mb/s) and 802.11b (1 to 11 Mb/s). A frame in
  a newer format is logged as "header not read" with its format, length and
  airtime.
- **One channel, and a scan on request.** The scan walks the band, lists the
  networks and gives the channel back. Picking a network goes to its channel.
- **Addresses are shown in full, always**, access points' and devices', as are
  the names a device asks for. The operator was offered labels instead, and was
  told that these follow people who are not theirs to ask.
- **Memory**: the last 500 frames or so, and one row per network and per device
  for the run. In memory, gone when the program ends.
- **A button saves the frames held to a pcap file.** The program writes no other.
- **Arrangement**: networks on the left, the selected one's details and devices
  under them. On the right a channel-use strip over the frame log, which has
  most of the height. **Show charts** opens the signal analysis.
- **2.4 GHz first.** 5 GHz waits for ticket 07.
- Where names and addresses may go is ADR-0033's second amendment.

## Settled by this repository's own rules

- A frame is believed when its check sequence passes (ADR-0032's reason). Those
  that fail are counted in the decode funnel and show no address.
- What was not heard is said: samples lost, and time spent behind.
- A receiver that cannot give 20 MS/s is refused before anything is tuned, as
  for 5G (ADR-0034). That is every RTL-SDR.
- No DSP library (ADR-0003).

## What the receiver cannot read

A header is sent in its frame's own format. Newer data frames are often 80 MHz
wide, where a B210 covers 56, and often carry several streams at once, where the
program listens on one antenna. So no amount of decoding gives every header.
Single-stream 20 MHz 802.11n, ac and ax could be added later and are not in this.

Acknowledgements and CTS name their receiver and not their sender, so who sent
them is an inference and is not shown as a fact.

## Measured here, 2027-01-02

One second each on the B210 at 20 MS/s, with a crude detector: repetition every
16 samples for a/g, the Barker sequence for 802.11b. Nothing was decoded, and
the recordings were deleted.

| MHz | a/g starts | strongest over noise | 802.11b bursts | busy |
|---|---|---|---|---|
| 2412 | 86 | 25 dB | 234 | 23% |
| 2437 | 91 | 18 dB | 0 | 9% |
| 2462 | 22 | 26 dB | 85 | 20% |

- Both formats are in use, so 802.11b is needed. A zero from this detector is
  not a finding.
- The median a/g start is 10 to 12 dB over the noise: enough for the slow rates,
  which beacons use, and not for 54 Mb/s.
- This computer's own WiFi card lists 35 networks at 2.4 GHz and 8 at 5.
- **The program cannot tune above 4294.967295 MHz.** `parse_frequency()` refuses
  it, because a frequency is a `uint32_t` of hertz throughout. The band picker
  offers the 5 GHz bands all the same.

Not measured: whether the program keeps up with a decoder at 20 MS/s.

## Not in it

Decrypting anything, sending anything, Bluetooth, and 6 GHz.
