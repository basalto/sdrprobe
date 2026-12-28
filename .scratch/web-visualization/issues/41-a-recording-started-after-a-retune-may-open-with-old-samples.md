# 41 - A recording started just after a retune may open with old samples

Status: resolved
Raised 2026-12-27, reviewing ticket 40.

On the B210 a retune does not restart the worker or flush. A recording started
right after one can open with a block partly filled at the old frequency, under
a sidecar naming the new one. At most a block or so, 65 ms each.

Read from `soapy_stream()`, not observed. Measure it first: retune between two
known carriers, record at once, and look at the first blocks.

## Comments

**2026-12-28, measured on the B210 and fixed.** Retune over the link, `srd
record 0.5` in the next line, sixteen times for each step, at 2 MS/s. The first
milliseconds were read against the second half of the same recording.

| step | before | after |
|---|---|---|
| none (control, 10 recordings) | clean | - |
| 3 MHz, 89.5 and 92.5 | 13 of 16 wrong: up to 50 ms of the old tuning, 7 dB away, then about 3.5 ms of zeros | none |
| 344 MHz, 89.5 and 433.9 | 16 of 16 wrong: 10 to 63 ms of exact zeros, then a transient | none |

So the ticket was right about a small step and wrong about a wide one, where
what opens the file is nothing at all. Everything was inside the first block.

A live retune now says there are samples to wait out
(`receiver_lifecycle.samples_settle`), and `acquisition_wait_out()` keeps
nothing until the block being filled and the profile's settle have gone by:
three blocks, 0.2 s, at 2 MS/s. The recording is still its full length. The
ring behind the signal menu had the same fault and has the same wait; the
screen is not held up. A receiver whose worker is restarted (RTL-SDR) flushes
instead and is unchanged; it was not measured. Nor was Settings' Apply on the
B210, which restarts the worker where there is nothing to flush.
