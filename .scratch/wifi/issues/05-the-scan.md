# 05 - The WiFi scan

Status: resolved
Blocked by: 04

## What to do

- A session shaped as the other scans: it says where it wants the receiver and
  is told whether it got there. A refused tuning ends it with a sentence.
- Channels 1 to 13. A beacon comes every 102.4 ms, and one can be lost to a
  collision. **Measure the time to stay on each**: how many networks are found
  against the dwell, and where it stops paying.
- A network heard from two channels is one network, on the channel it names.
- When it ends, or is stopped, the receiver goes back. Another view or a
  calibration stops it.
- Picking a network goes to its channel.
- `--wifi-scan` and `--technology wifi --decode`. Without the flag that asks,
  they give channel, security, level and counts, and no name or address. Exit
  codes as `block_loop.h` says.

## Checks

- The session: a refusal, a stop, one network from two channels.
- The report's default output holds none of the planted names or addresses.
- On air: the list against the computer's own WiFi card, by count and channel.

## Comments

**2027-01-02.** 0.6 s on each channel, 10 s in all. Networks found on air, three
scans each:

| stay | networks |
|---|---|
| 0.3 s | 24, 25, 25 |
| 0.6 s | 30, 30, 29 |
| 1.0 s | 33, 32, 31 |

Recordings of 1, 6 and 11 flatten earlier, at 0.2 to 0.3 s: on air the weakest
ones are there only some of the time. A second scan adds to the first, as the
lists stay.

Against this computer's WiFi card, at a stay of 0.3 s: 21 here, 31 there, 17 in
both, **and the same channel for all 17**.
