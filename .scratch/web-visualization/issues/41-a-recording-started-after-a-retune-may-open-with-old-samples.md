# 41 - A recording started just after a retune may open with old samples

Status: needs-triage
Raised 2026-12-27, reviewing ticket 40.

On the B210 a retune does not restart the worker or flush. A recording started
right after one can open with a block partly filled at the old frequency, under
a sidecar naming the new one. At most a block or so, 65 ms each.

Read from `soapy_stream()`, not observed. Measure it first: retune between two
known carriers, record at once, and look at the first blocks.

## Comments
