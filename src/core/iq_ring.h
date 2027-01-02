#ifndef IQ_RING_H
#define IQ_RING_H

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include "core/device_profile.h"
#include "core/hertz.h"

/*
 * Transversal rolling ring buffer of raw I/Q samples.
 *
 * Maintains a rolling window of historical samples in memory (e.g. 30 seconds),
 * allowing retrospective capture extraction, signal analysis, and auto-saving of
 * detected transmissions.
 *
 * Thread-safe: pushed by the acquisition worker, read by UI / analysis threads.
 * Links -lm only.
 */

#define IQ_RING_DEFAULT_SECONDS 30.0

struct iq_ring {
    pthread_mutex_t mutex;
    int mutex_ready;
    unsigned char *buffer;
    size_t capacity_bytes;
    size_t head;            /* Next write offset in buffer */
    size_t filled_bytes;    /* Number of valid bytes currently in buffer */
    double duration_seconds;/* Desired history span in seconds */

    /* Metadata of current samples in buffer */
    uint32_t sample_rate;
    enum sample_format format;
    float full_scale;
    unsigned bytes_per_pair;
    hertz frequency_hz;
    int gain_tenths;        /* value in gain_unit, not always tenths */
    enum gain_unit gain_unit;
    int manual_gain;
    double ppm;
    char source[128];
    char tuner[32];
    double latest_now;      /* Monotonic time of newest block */

    /* The stream position after the newest pair, and how many pairs up to it
       follow on from each other without a gap. */
    uint64_t end_pair;
    uint64_t run_pairs;
};

struct iq_snapshot {
    unsigned char *data;
    size_t byte_count;
    size_t pair_count;
    double duration_seconds;
    double age_seconds;

    /* Metadata active when these samples were captured */
    uint32_t sample_rate;
    hertz frequency_hz;
    enum sample_format format;
    float full_scale;
    unsigned bytes_per_pair;
    int gain_tenths;        /* value in gain_unit, not always tenths */
    enum gain_unit gain_unit;
    int manual_gain;
    double ppm;
    char source[128];
    char tuner[32];
};

/* Initialize ring buffer with target duration (e.g. 30.0s). */
int iq_ring_init(struct iq_ring *ring, double duration_seconds);

/* Free allocated memory and destroy mutex. */
void iq_ring_free(struct iq_ring *ring);

/* Reconfigure buffer size for new sample rate / format. */
int iq_ring_configure(struct iq_ring *ring, uint32_t sample_rate,
                      enum sample_format format, float full_scale,
                      hertz frequency_hz, int gain_tenths,
                      enum gain_unit gain_unit, int manual_gain, double ppm,
                      const char *source, const char *tuner);

/* Push a new block of raw I/Q bytes into the ring buffer. */
void iq_ring_push(struct iq_ring *ring, const unsigned char *data,
                  size_t len, double now);

/* The same, saying where in the stream the block begins. What was pushed before
   and does not lead up to there is on the far side of a gap. */
void iq_ring_push_at(struct iq_ring *ring, const unsigned char *data,
                     size_t len, double now, uint64_t first_pair);

/*
 * Read on through the stream: up to `max_pairs` from `*position` into `out`,
 * which holds that many at `bytes_per_pair`. Returns how many.
 *
 * Where the ring has not got `*position`, because it has been written over or
 * there is a gap after it, `*position` moves to the oldest pair that leads
 * without a gap to the newest. `*end` is the position after the newest.
 */
size_t iq_ring_read_on(struct iq_ring *ring, uint64_t *position,
                       unsigned char *out, size_t max_pairs,
                       unsigned bytes_per_pair, uint64_t *end);

/*
 * Extract an owned sample snapshot carrying its bytes and coherent metadata.
 *
 * Caller owns the returned pointer and must free it with iq_snapshot_free().
 * Returns NULL if the ring has no data or inputs are invalid.
 */
struct iq_snapshot *iq_ring_extract_snapshot(struct iq_ring *ring,
                                             double age_seconds,
                                             double duration_seconds);

/* Free an extracted snapshot and its owned sample buffer. */
void iq_snapshot_free(struct iq_snapshot *snap);

/*
 * Save an extracted snapshot to `path` (.bin) and its JSON sidecar (.json).
 * Returns 0 on success, -1 on failure.
 */
int iq_snapshot_save(const struct iq_snapshot *snap, const char *path,
                     const char *technology);

/*
 * Extract a time slice centered at `age_seconds` ago with span `duration_seconds`.
 *
 * Deprecated caller-allocated form; use iq_ring_extract_snapshot() instead.
 * Returns 0 on success, -1 if no data is available.
 */
int iq_ring_extract_slice(struct iq_ring *ring, double age_seconds,
                          double duration_seconds, unsigned char *out_buf,
                          size_t max_bytes, size_t *actual_bytes_out,
                          uint32_t *sample_rate_out, hertz *freq_out,
                          enum sample_format *format_out, float *full_scale_out);

/*
 * Save a time slice centered at `age_seconds` ago with span `duration_seconds`
 * to `path` (.bin) and write a matching JSON sidecar (.json).
 */
int iq_ring_save_slice(struct iq_ring *ring, double age_seconds,
                       double duration_seconds, const char *path,
                       const char *technology);

/* Returns how many seconds of contiguous data are currently stored in the ring. */
double iq_ring_available_seconds(struct iq_ring *ring);

#endif /* IQ_RING_H */
