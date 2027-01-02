# 06 - Save the frames held to a pcap file

Status: ready-for-agent
Blocked by: 04

## What to do

- A button, and the command behind it. It writes the frames in the log to
  `captures/`, which git ignores, and says the path. Readable by its owner only.
- With radiotap headers, so that time, channel, rate and level come along.
- **Cut each frame where the program stopped reading it.** Beacons, probe
  responses and probe requests go whole. Any other is its header and no more,
  with the original length in the record: pcap has a field for that.
- Do the cutting when a frame is kept in memory and not when it is saved, so
  there are no contents to leak.
- The help entry says the file names other people's devices.

A raw recording, which the program can already make, holds everything sent on
the channel, contents included. Say that in the help too.

## Checks

- A planted data frame with known contents: those bytes are in neither the log's
  memory nor the file.
- The file read back field by field, and opened once by hand in Wireshark.
