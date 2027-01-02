# 07 - Decode a capture once, then ask

Status: resolved, 2027-01-02

`tests/pipelines.sh` keeps what the program said for each command line. That
saved only 1.3 s of 27.7: most runs were different ones. What helped is that its
groups are five suites, the longest 7 s, so a change under `src/` no longer
waits 24 s for one script. The 60 checks are the same ones.
