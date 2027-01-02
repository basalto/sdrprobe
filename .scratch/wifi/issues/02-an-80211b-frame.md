# 02 - An 802.11b frame, from samples to a checked header

Status: resolved
Blocked by: 01

Many 2.4 GHz networks send their beacons at 1 Mb/s, in a modulation that shares
nothing with a/g's. Without this they are missing from the list.

## What to do

- 1 and 2 Mb/s (Barker, differential), 5.5 and 11 (CCK), with the long preamble
  and the short one.
- **11 Mchip/s does not divide 20 MS/s**: 1.818 samples to a chip, so timing is
  recovered and drifts through a frame. Changing the rate for it is not an
  option, since a/g needs 20 and both are heard at once.
- The header has a 16-bit check of its own, unlike a/g's signal field.
- The same frame structure comes out, and everything after that is ticket 01's.

## Checks

As ticket 01. There is no worked example in the standard to lean on, so what
establishes this is a live beacon whose check sequence passes, and whose
contents agree with what the computer's own WiFi card says of that network.

## Comments

**2027-01-02.** `src/tech/wifi_dsss.c`. Three frames in four of 120 octets at
-3 dB for 1 Mb/s, 2 dB for 2, 1 dB for 5.5 and 4 dB for 11.

- **Chips taken between samples were not enough**: 11 Mb/s read 13 frames of 20
  at any level, by where the chips fell. A filter of 16 taps at two samples a
  chip is now fitted on the preamble and the header, which are known by then,
  and follows the sender's clock through the frame. It reads 20 of 20, and with
  an echo 9 samples late.
- It is what WiFi is here: with a/g alone the same recordings gave 17 frames,
  and with this 557, 448 of them beacons at 1 Mb/s. Energy with no frame found
  went from a quarter of the time to 6, 9 and 1%.
- The agreement with the computer's WiFi card is in ticket 01.
