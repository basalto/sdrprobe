# 05 - The Viewer link's client waits for a message

Status: resolved, 2027-01-02

`check-viewer-link` pumped its client for a fixed number of rounds, each with a
timeout, after every step: 47 s. `client_settle()` takes what the server owes
and then a ping and its answer: 0.5 s. 40 runs alone and 48 beside one another
had no failure.
