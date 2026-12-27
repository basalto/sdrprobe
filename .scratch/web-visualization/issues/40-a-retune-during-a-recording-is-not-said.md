# 40 - A retune during a recording is not said

Status: needs-triage
Raised 2026-12-27, reviewing the web parity branch.

Nothing stops or marks a recording when the receiver is retuned under it. The
sidecar keeps the frequency and the sample rate the recording started with, and
the page says "saved". Opening the LTE view during a 30 s SRD recording changes
the rate too, so the rest of the file is read at the wrong one.

The recorder has always done this and the window shares it. A browser makes it
easier to reach, because a second page can retune.

Two directions: refuse a retune while recording, or end the recording there and
say so.

## Comments
