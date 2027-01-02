# 04 - One module replays a capture

Status: resolved, 2027-01-02

Ten suites each opened a capture, converted it and fed it a block at a time,
and several walked the same one again for every test. `tests/capture.h` does it,
and keeps a walk already made for the next test that asks. Walks made twice to
show that the answer repeats are still made twice.

`check-nr-view` is not one of them and was slow for another reason: it began 300
scans and freed none, 8.7 GB, which took memory from everything beside it. It
frees them now and uses 77 MB; 7.6 s of processor time.
