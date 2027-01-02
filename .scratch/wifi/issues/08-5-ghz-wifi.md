# 08 - WiFi at 5 GHz

Status: resolved
Blocked by: 05, 07

## What to do

- Channels 36 to 64 and 100 to 140, twenty megahertz each: 19 of them. They do
  not overlap, and there is no 802.11b.
- A band picker for the scan and the channel list.
- A wide network's beacon is on its primary channel, which is where picking it
  goes. Show its width.
- Quiet is less surprising here: more of the traffic is wide, and is logged as
  "header not read" from the part that is heard.

## Checks

- The channel numbers and their frequencies, both ways, with the gaps between.
- On air: the operator's own network, 5240 MHz on 2027-01-02, is listed on
  channel 48.

## Comments

Done 2027-01-02, version 0.98.0.

- **2.4 GHz** and **5 GHz** are buttons before the channel picker. The one lit
  is the band of the channel listened to, which the picker lists and Scan walks.
  Going back to a band goes to the channel last chosen in it. A band the
  receiver does not reach has no button.
- `--wifi-scan` takes `2.4` or `5`.
- At 5 GHz 802.11b is not looked for.
- A row of the networks goes to its channel in the other band too.

Measured on air, `--wifi-scan 5` on the B210: 19 channels in 19 s, none of the
time passed by, 15 access points on channels 36, 48, 100 and 112. This
computer's own WiFi card listed 13 at 5 GHz; 11 of those were found, each on the
channel the card gives, and the other 2, on 100 and 128, were not. The
operator's own network is listed on channel 48, 80 MHz wide. 26 frames were of a
newer format, against 110 read.

Bluetooth, 6 GHz and channels 149 and up are not in it.

**2027-01-02, after review.** `--wifi-scan 5` on a receiver that does not reach
5 GHz says so and exits 1, where it printed nothing and exited 0. A receiver that
reaches only 5 GHz opens on 36. `--technology wifi --decode` refuses a
`--frequency` that is not the middle of a channel, where it went to channel 6
without saying so.
