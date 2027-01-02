# 08 - WiFi at 5 GHz

Status: ready-for-agent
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
