#ifndef STREAM_GATE_H
#define STREAM_GATE_H

/*
 * Stopping a stream from another thread, whenever that happens to be.
 *
 * A stop can come before the stream is running. Cleared after the stream was
 * set up, the flag wiped out a stop that had come first, and the caller then
 * waited for ever for a worker that never ended. So a stop is refused until
 * the stream is open, and the caller tries again, as librtlsdr has it.
 */
struct stream_gate {
    int open;
    int stop;
};

/* The first thing a stream does, before anything that takes time. */
static inline void stream_gate_open(struct stream_gate *g) {
    __atomic_store_n(&g->stop, 0, __ATOMIC_SEQ_CST);
    __atomic_store_n(&g->open, 1, __ATOMIC_SEQ_CST);
}

/* And the last. */
static inline void stream_gate_close(struct stream_gate *g) {
    __atomic_store_n(&g->open, 0, __ATOMIC_SEQ_CST);
}

/* 0 when the stream will stop, -1 when there is none to stop yet. */
static inline int stream_gate_stop(struct stream_gate *g) {
    if (!__atomic_load_n(&g->open, __ATOMIC_SEQ_CST))
        return -1;
    __atomic_store_n(&g->stop, 1, __ATOMIC_SEQ_CST);
    return 0;
}

static inline int stream_gate_stopping(const struct stream_gate *g) {
    return __atomic_load_n(&g->stop, __ATOMIC_SEQ_CST);
}

#endif
