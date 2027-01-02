# Latest-block single-slot handoff between acquisition and rendering

## Status

accepted; amended 2027-01-02

## Context and decision

`sdrprobe` acquires 256 KB sample blocks on a worker thread (the librtlsdr
async callback or the file-playback pacer) and renders on the main thread. The
handoff is **one mutex-guarded, overwriteable slot** — the most recent block —
not a FIFO/ring buffer. If the renderer has not consumed the previous block,
`publish_block` overwrites it and increments a dropped-block counter;
`consume_latest` copies a block only when its generation differs from the last
one it read (see `struct latest_block`, `publish_block`, `consume_latest` in
`src/runtime/acquisition.c`).

## Considered options

- **FIFO / ring buffer** preserving every block — rejected.

## Consequences

- A live visualizer values **freshness over continuity**: showing the newest
  data matters more than never dropping a block, so replacing stale unread data
  is intentional.
- Memory is bounded to a single slot, and the acquisition callback never blocks
  on the renderer (no backpressure into librtlsdr).
- Dropped blocks are **counted, not queued**, so the HUD can surface that the
  renderer is falling behind.
- This suits display; it is *not* suitable for lossless capture or decoding,
  which would need a real queue.
- Raw-I/Q recording therefore does **not** read the slot. `record_capture`
  writes from the acquisition thread inside `publish_block`, upstream of the
  lossy handoff, so a capture holds every block the receiver delivered without
  adding a queue. A recording driven off `consume_latest` silently inherits the
  drops and leaves a spliced file that still looks well-formed — the failure
  this consequence warned about, and one the Record button did hit; see
  `.scratch/capture-integrity/issues/01-record-drops-blocks.md`.
- **Headless file playback takes the other side of that trade.** A capture read
  by a script is not a live visualizer: nothing is watching, so freshness buys
  nothing, and a dropped block changes the answer. `acquisition_set_lossless()`
  makes the *file* worker wait for the consumer to empty the slot instead of
  overwriting it, and stop pacing to real time. This is backpressure rather
  than a queue — the slot and its counters are unchanged, and the waiting
  publisher is woken by `request_worker_stop` as well as by a consumer, so a
  shutdown does not strand it.

  It is never set for a live receiver. Blocking the librtlsdr callback stalls
  the USB stream and loses samples for real, which is the backpressure this
  decision rejected in the first place.

  Until this existed, the same capture decoded 6 Mode S frames on an idle
  machine and 1 on a busy one, because the headless idle poll is 100 ms and a
  block covers 65.5. Every assertion about a decode was therefore a coin toss;
  `check-pipelines` now decodes a capture twice and requires the same answer
  (ADR-0012).

## Amendment, 2027-01-02 -- what a block is, and the ring beside the slot

**A block is 131072 I/Q pairs, not 256 KB.** The two were the same while every
sample was 8-bit. A 16-bit container makes the block 512 KB, and counting in
bytes would have halved the time it covers, which cost decodes
(`.scratch/device-model/issues/09-a-block-in-pairs-or-in-bytes.md`).

**There is an I/Q ring now, and it is not the one rejected above.** That was a
queue between acquisition and rendering. `struct iq_ring` holds the last
seconds of samples, filled by the acquisition thread upstream of the slot, as a
recording is. Nobody consumes it in order: a reader takes a copy of a stretch
that has already been heard. It is for what one block cannot hold or what was
noticed too late: a signal picked off the waterfall, an SRD transmission that
did not decode, and a 5G look. Nothing waits for a reader, so the slot and its
rule are unchanged.
