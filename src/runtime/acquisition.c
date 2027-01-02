#define _POSIX_C_SOURCE 200809L

#include "runtime/acquisition.h"
#include "core/capture_sidecar.h"
#include "core/hertz.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

/* Write the capture's companion metadata. A raw .bin says nothing about how it
   was made, and the tuning convention matters as much as the samples: reading
   testfiles/gsm_arfcn_69.bin correctly depends on knowing it was tuned 400 kHz
   below the channel, which lived only in prose. Called with record_mutex held.
   A failure here is reported but does not invalidate the .bin. */
static void record_write_sidecar(struct acquisition *acq, double seconds) {
    char path[sizeof(acq->record_path) + 8];
    capture_sidecar_path(acq->record_path, path, sizeof(path));

    FILE *f = fopen(path, "w");
    if (!f) {
        fprintf(stderr, "Cannot write %s: %s\n", path, strerror(errno));
        return;
    }
    fprintf(f, "{\n");
    /* Distinguishes a sidecar written at record time from one reconstructed
       for an older capture, where some fields may be unknown. */
    fprintf(f, "  \"provenance\": \"recorded by sdrprobe\",\n");
    fprintf(f, "  \"format\": \"%s\",\n",
            acq->record_format == SAMPLE_FORMAT_S16
                ? "signed 16-bit little-endian interleaved I/Q, 0 = zero"
                : "unsigned 8-bit interleaved I/Q, mid-scale = zero");
    /* The number dBFS is relative to. Prose could not say which of two 16-bit
       full scales a file used; this can. */
    fprintf(f, "  \"full_scale\": %.1f,\n", (double)acq->record_full_scale);
    fprintf(f, "  \"bytes_per_pair\": %u,\n",
            device_format_bytes_per_pair(acq->record_format));
    if (acq->record_technology[0])
        fprintf(f, "  \"technology\": \"%s\",\n", acq->record_technology);
    fprintf(f, "  \"center_frequency_hz\": %" PRIhertz ",\n",
            acq->record_frequency_hz);
    fprintf(f, "  \"sample_rate_hz\": %u,\n", acq->record_sample_rate);
    /* The gain is written in the device's own unit: an RTL tuner's tenths of a
       dB, or an AD9361's gain-table index -- calling an index "gain_db" was a
       lie (index 40 read as "4.0 dB"). */
    if (!acq->record_manual_gain)
        fprintf(f, "  \"gain_db\": \"auto\",\n");
    else if (acq->record_gain_unit == GAIN_UNIT_INDEX)
        fprintf(f, "  \"gain_index\": %d,\n", acq->record_gain_tenths);
    else if (acq->record_gain_unit == GAIN_UNIT_DB)
        fprintf(f, "  \"gain_db\": %d,\n", acq->record_gain_tenths);
    else
        fprintf(f, "  \"gain_db\": %.1f,\n", acq->record_gain_tenths / 10.0);
    fprintf(f, "  \"ppm\": %g,\n", acq->record_ppm);
    if (acq->record_arfcn > 0) {
        fprintf(f, "  \"gsm_arfcn\": %d,\n", acq->record_arfcn);
        /* The channel sits this far above the tuned centre; a decoder needs
           it, and it is not recoverable from the samples alone. */
        fprintf(f, "  \"carrier_offset_hz\": %.0f,\n",
                acq->record_carrier_offset_hz);
    }
    fprintf(f, "  \"source\": \"%s\",\n", acq->record_source);
    fprintf(f, "  \"tuner\": \"%s\",\n", acq->record_tuner);
    fprintf(f, "  \"started_at\": \"%s\",\n", acq->record_started_at);
    fprintf(f, "  \"duration_seconds\": %.3f,\n", seconds);
    fprintf(f, "  \"bytes\": %llu,\n",
            (unsigned long long)acq->record_bytes);
    /* Non-zero means the capture is not contiguous: blocks arrived short, so
       samples are missing and any timeline derived from it is suspect. */
    fprintf(f, "  \"short_blocks\": %llu\n",
            (unsigned long long)acq->record_short_blocks);
    fprintf(f, "}\n");
    if (fclose(f) != 0)
        fprintf(stderr, "Cannot close %s: %s\n", path, strerror(errno));
}

static void record_capture(struct acquisition *acq, const unsigned char *data,
                           uint32_t len) {
    pthread_mutex_lock(&acq->record_mutex);
    if (!acq->recording || !acq->record_file) {
        pthread_mutex_unlock(&acq->record_mutex);
        return;
    }
    /* A block that is not the full size is a real gap in the signal, not just
       a short write; the capture is no longer contiguous and must say so. */
    if (len != acquisition_block_bytes(acq))
        acq->record_short_blocks++;
    size_t written = fwrite(data, 1, len, acq->record_file);
    acq->record_bytes += written;
    if (written != (size_t)len ||
        acq->record_bytes >= acq->record_limit_bytes) {
        int truncated = (written != (size_t)len);
        int why = errno;        /* the sidecar below may set its own */
        uint64_t bytes = acq->record_bytes;
        uint64_t shorts = acq->record_short_blocks;
        char path[sizeof(acq->record_path)];
        snprintf(path, sizeof(path), "%s", acq->record_path);
        record_write_sidecar(acq, (double)acq->record_bytes /
                                  ((double)acq->record_sample_rate *
                                   (double)acq->record_bytes_per_pair));
        fclose(acq->record_file);
        acq->record_file = NULL;
        acq->recording = 0;
        if (truncated)
            snprintf(acq->record_error, sizeof(acq->record_error),
                     "stopped short: %s", strerror(why));
        else if (shorts)
            snprintf(acq->record_error, sizeof(acq->record_error),
                     "samples are missing: %llu block(s) arrived short",
                     (unsigned long long)shorts);
        pthread_mutex_unlock(&acq->record_mutex);
        if (truncated)
            fprintf(stderr, "Recording %s truncated: %s\n", path,
                    strerror(why));
        else if (shorts)
            fprintf(stderr,
                    "Recorded %.1f MB to %s, but %llu block(s) were short: "
                    "the capture is NOT contiguous.\n",
                    bytes / 1e6, path, (unsigned long long)shorts);
        else
            fprintf(stderr, "Recorded %.1f MB to %s\n", bytes / 1e6, path);
        return;
    }
    pthread_mutex_unlock(&acq->record_mutex);
}

/* The next block does not follow on from the last one. */
static void stream_break(struct acquisition *acq) {
    pthread_mutex_lock(&acq->latest.mutex);
    acq->stream_pairs += ACQUISITION_BREAK_PAIRS;
    pthread_mutex_unlock(&acq->latest.mutex);
}

void acquisition_wait_out(struct acquisition *acq, double settle_seconds) {
    uint64_t block = acquisition_block_bytes(acq);
    uint64_t pairs = settle_seconds > 0.0
                         ? (uint64_t)(settle_seconds * acq->sample_rate) : 0;

    pthread_mutex_lock(&acq->record_mutex);
    acq->settle_bytes = block + pairs * (block / SAMPLE_BLOCK_PAIRS);
    pthread_mutex_unlock(&acq->record_mutex);
    stream_break(acq);
}

/* Whether this block arrived too soon after a retune to be kept. */
static int still_settling(struct acquisition *acq, uint32_t len) {
    int settling;

    pthread_mutex_lock(&acq->record_mutex);
    settling = acq->settle_bytes > 0;
    acq->settle_bytes -= len < acq->settle_bytes ? len : acq->settle_bytes;
    pthread_mutex_unlock(&acq->record_mutex);
    return settling;
}

static void publish_block_at(struct acquisition *acq,
                             const unsigned char *data, uint32_t len,
                             double ended_at) {
    struct latest_block *latest = &acq->latest;
    uint32_t valid_len;
    uint64_t first_pair;

    pthread_mutex_lock(&latest->mutex);
    if (latest->stop) {
        pthread_mutex_unlock(&latest->mutex);
        return;
    }
    first_pair = acq->stream_pairs;
    acq->stream_pairs += len / (acq->bytes_per_pair ? acq->bytes_per_pair : 2);
    if (len == 0 || len > SAMPLE_BLOCK_BYTES_MAX) {
        latest->malformed_blocks++;
        pthread_mutex_unlock(&latest->mutex);
        return;
    }
    valid_len = len & ~UINT32_C(1);
    if (valid_len != len)
        latest->malformed_blocks++;
    if (valid_len == 0) {
        pthread_mutex_unlock(&latest->mutex);
        return;
    }
    /* Wait for the slot to be emptied rather than overwriting it. Only a file
       worker ever does this; request_worker_stop() broadcasts, so a shutdown
       does not leave the worker waiting on a consumer that has stopped. */
    while (latest->lossless && latest->ready && !latest->stop)
        pthread_cond_wait(&latest->drained, &latest->mutex);
    if (latest->stop) {
        pthread_mutex_unlock(&latest->mutex);
        return;
    }
    if (latest->ready)
        latest->overwritten_blocks++;
    memcpy(latest->data, data, valid_len);
    latest->len = valid_len;
    latest->ended_at = ended_at;
    latest->first_pair = first_pair;
    latest->generation++;
    latest->published_blocks++;
    latest->ready = 1;
    pthread_mutex_unlock(&latest->mutex);

    if (still_settling(acq, valid_len))
        return;
    iq_ring_push_at(&acq->ring, data, valid_len, 0.0, first_pair);
    record_capture(acq, data, valid_len);
}

void publish_block(struct acquisition *acq, const unsigned char *data,
                   uint32_t len) {
    struct timespec now;

    /* Before the slot is asked for, which can wait. */
    clock_gettime(CLOCK_MONOTONIC, &now);
    publish_block_at(acq, data, len,
                     (double)now.tv_sec + (double)now.tv_nsec / 1e9);
}

static void finish_worker(struct acquisition *acq, const char *error) {
    pthread_mutex_lock(&acq->latest.mutex);
    acq->latest.worker_reading = 0;
    acq->latest.worker_done = 1;
    if (error) {
        acq->latest.worker_failed = 1;
        snprintf(acq->latest.worker_error, sizeof(acq->latest.worker_error),
                 "%s", error);
    }
    pthread_mutex_unlock(&acq->latest.mutex);
}

static int begin_worker_read(struct acquisition *acq) {
    int begin;

    pthread_mutex_lock(&acq->latest.mutex);
    begin = !acq->latest.stop;
    acq->stream_pairs += ACQUISITION_BREAK_PAIRS;
    if (begin)
        acq->latest.worker_reading = 1;
    else
        acq->latest.worker_done = 1;
    pthread_mutex_unlock(&acq->latest.mutex);
    return begin;
}

/* The receiver dropped some: a recording under way has a gap in it, and says
   so as it does for a block that came short. */
static void samples_lost(struct acquisition *acq) {
    stream_break(acq);
    pthread_mutex_lock(&acq->record_mutex);
    if (acq->recording && acq->settle_bytes == 0)
        acq->record_short_blocks++;
    pthread_mutex_unlock(&acq->record_mutex);
}

/* device_block_fn: the backend hands blocks here, whichever backend it is. */
void receiver_callback(void *ctx, const uint8_t *buffer, uint32_t len) {
    struct acquisition *acq = ctx;

    if (!buffer) {
        samples_lost(acq);
        return;
    }
    publish_block(acq, buffer, len);
}

void *receiver_worker(void *arg) {
    struct acquisition *acq = arg;
    int result;
    char error[160];

    if (!begin_worker_read(acq))
        return NULL;
    result = device_stream(acq->source, receiver_callback, acq,
                           (uint32_t)acquisition_block_bytes(acq));
    pthread_mutex_lock(&acq->latest.mutex);
    int stopped = acq->latest.stop;
    pthread_mutex_unlock(&acq->latest.mutex);
    if (!stopped) {
        if (result < 0)
            snprintf(error, sizeof(error),
                     "The receiver stopped sending samples (%d). It may have "
                     "been disconnected.", result);
        else
            snprintf(error, sizeof(error),
                     "The receiver stopped sending samples. It may have been "
                     "disconnected.");
        finish_worker(acq, error);
    } else {
        finish_worker(acq, NULL);
    }
    return NULL;
}

static struct timespec playback_deadline(struct timespec start,
                                         uint64_t pairs, uint32_t rate) {
    struct timespec deadline = start;
    uint64_t seconds = pairs / rate;
    uint64_t remainder = pairs % rate;
    uint64_t nanoseconds = remainder * UINT64_C(1000000000) / rate;

    deadline.tv_sec += (time_t)seconds;
    deadline.tv_nsec += (long)nanoseconds;
    if (deadline.tv_nsec >= 1000000000L) {
        deadline.tv_sec++;
        deadline.tv_nsec -= 1000000000L;
    }
    return deadline;
}

static int compare_timespec(struct timespec left, struct timespec right) {
    if (left.tv_sec != right.tv_sec)
        return left.tv_sec < right.tv_sec ? -1 : 1;
    return (left.tv_nsec > right.tv_nsec) - (left.tv_nsec < right.tv_nsec);
}

int worker_stop_requested(struct acquisition *acq) {
    int stop;

    pthread_mutex_lock(&acq->latest.mutex);
    stop = acq->latest.stop;
    pthread_mutex_unlock(&acq->latest.mutex);
    return stop;
}

void request_worker_stop(struct acquisition *acq) {
    if (!acq->mutex_ready)
        return;
    pthread_mutex_lock(&acq->latest.mutex);
    acq->latest.stop = 1;
    /* A lossless publisher may be waiting for a consumer that will never come
       back; without this the join below it never returns. */
    pthread_cond_broadcast(&acq->latest.drained);
    pthread_mutex_unlock(&acq->latest.mutex);
}

static int sleep_until(struct acquisition *acq, struct timespec deadline) {
    while (!worker_stop_requested(acq)) {
        struct timespec now;
        struct timespec wake;
        int sleep_result;

        if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
            return errno;
        if (compare_timespec(now, deadline) >= 0)
            return 0;
        wake = now;
        wake.tv_nsec += 20000000L;
        if (wake.tv_nsec >= 1000000000L) {
            wake.tv_sec++;
            wake.tv_nsec -= 1000000000L;
        }
        if (compare_timespec(deadline, wake) < 0)
            wake = deadline;
        do {
            sleep_result = clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME,
                                           &wake, NULL);
        } while (sleep_result == EINTR && !worker_stop_requested(acq));
        if (sleep_result != 0 && sleep_result != EINTR)
            return sleep_result;
    }
    return 0;
}

void *file_worker(void *arg) {
    struct acquisition *acq = arg;
    unsigned char *block = acq->file_block;
    uint64_t position = 0;
    uint64_t published_pairs = 0;
    struct timespec start;
    char error[160];
    int lossless;

    if (!begin_worker_read(acq))
        return NULL;
    pthread_mutex_lock(&acq->latest.mutex);
    lossless = acq->latest.lossless;
    pthread_mutex_unlock(&acq->latest.mutex);
    if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) {
        snprintf(error, sizeof(error), "Cannot read monotonic clock: %s",
                 strerror(errno));
        finish_worker(acq, error);
        return NULL;
    }

    const size_t block_bytes = acquisition_block_bytes(acq);
    const double byte_rate =
        (double)(block_bytes / SAMPLE_BLOCK_PAIRS) * acq->sample_rate;

    while (!worker_stop_requested(acq)) {
        size_t filled = 0;
        int wrapped = 0;

        while (filled < block_bytes && !worker_stop_requested(acq)) {
            uint64_t available = acq->capture_bytes - position;
            size_t wanted = block_bytes - filled;
            if (available < wanted)
                wanted = (size_t)available;
            size_t got = fread(block + filled, 1, wanted, acq->capture);
            if (got != wanted) {
                if (ferror(acq->capture))
                    snprintf(error, sizeof(error), "Capture read failed: %s",
                             strerror(errno));
                else
                    snprintf(error, sizeof(error),
                             "Capture ended before its measured length");
                finish_worker(acq, error);
                return NULL;
            }
            filled += got;
            position += got;
            if (position == acq->capture_bytes) {
                /* One pass only: publish whatever the last block holds and
                   report a clean end, so a script decoding a capture stops
                   instead of decoding it again. */
                if (!acq->capture_loop) {
                    if (filled > 0)
                        publish_block_at(acq, block, (uint32_t)filled,
                                         (double)position / byte_rate);
                    finish_worker(acq, NULL);
                    return NULL;
                }
                if (fseeko(acq->capture, 0, SEEK_SET) != 0) {
                    snprintf(error, sizeof(error), "Cannot loop capture: %s",
                             strerror(errno));
                    finish_worker(acq, error);
                    return NULL;
                }
                position = 0;
                wrapped = 1;
            }
        }
        if (worker_stop_requested(acq))
            break;

        /* A block is SAMPLE_BLOCK_PAIRS pairs on every container now, so this
           is a constant again -- and it is the *pair* count, which is what
           real time is measured in. */
        published_pairs += SAMPLE_BLOCK_PAIRS;
        publish_block_at(acq, block, (uint32_t)block_bytes,
                         (double)(position ? position
                                           : acq->capture_bytes) / byte_rate);
        if (wrapped)
            stream_break(acq);
        /* Pacing exists so playback looks like a receiver. A lossless run has
           no display to feed and publish_block already waits for the consumer,
           so pacing would only make the check slower. */
        if (lossless)
            continue;
        struct timespec deadline = playback_deadline(
            start, published_pairs, acq->sample_rate);
        int sleep_result = sleep_until(acq, deadline);
        if (sleep_result != 0) {
            snprintf(error, sizeof(error), "Capture pacing failed: %s",
                     strerror(sleep_result));
            finish_worker(acq, error);
            return NULL;
        }
    }

    finish_worker(acq, NULL);
    return NULL;
}

uint64_t acquisition_stream_position(struct acquisition *acq) {
    uint64_t at;

    pthread_mutex_lock(&acq->latest.mutex);
    at = acq->stream_pairs;
    pthread_mutex_unlock(&acq->latest.mutex);
    return at;
}

int consume_latest(struct acquisition *acq, struct slot_snapshot *snapshot) {
    struct latest_block *latest = &acq->latest;
    int have_new = 0;

    pthread_mutex_lock(&latest->mutex);
    if (latest->ready && latest->generation != acq->consumed_generation) {
        memcpy(acq->raw, latest->data, latest->len);
        acq->raw_len = latest->len;
        acq->raw_ended_at = latest->ended_at;
        acq->raw_first_pair = latest->first_pair;
        acq->consumed_generation = latest->generation;
        latest->ready = 0;
        latest->processed_blocks++;
        have_new = 1;
        pthread_cond_signal(&latest->drained);
    }
    snapshot->published_blocks = latest->published_blocks;
    snapshot->processed_blocks = latest->processed_blocks;
    snapshot->overwritten_blocks = latest->overwritten_blocks;
    snapshot->malformed_blocks = latest->malformed_blocks;
    snapshot->worker_done = latest->worker_done;
    snapshot->worker_failed = latest->worker_failed;
    snprintf(snapshot->worker_error, sizeof(snapshot->worker_error), "%s",
             latest->worker_error);
    pthread_mutex_unlock(&latest->mutex);
    return have_new;
}


/* Begin recording to `path`. The tuning in `req` is only ever written to the
   sidecar: acquisition does not know how the receiver is tuned, so the caller
   supplies it. Snapshotting it here means the worker never reads live state. */
int acquisition_start_recording(struct acquisition *acq, const char *path,
                                const struct acquisition_record_request *req) {
    pthread_mutex_lock(&acq->record_mutex);
    int busy = acq->recording;
    pthread_mutex_unlock(&acq->record_mutex);
    if (busy)
        return -1;

    FILE *file = fopen(path, "wb");
    if (!file)
        return -1;

    time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);
    char started[32];
    strftime(started, sizeof(started), "%Y-%m-%dT%H:%M:%S", &local);

    pthread_mutex_lock(&acq->record_mutex);
    snprintf(acq->record_path, sizeof(acq->record_path), "%s", path);
    acq->record_frequency_hz = req->frequency_hz;
    acq->record_sample_rate = req->sample_rate;
    acq->record_format = req->format;
    acq->record_full_scale = req->full_scale;
    acq->record_bytes_per_pair = device_format_bytes_per_pair(req->format);
    if (acq->record_bytes_per_pair == 0)
        acq->record_bytes_per_pair = 2;
    acq->record_gain_tenths = req->gain_tenths;
    acq->record_gain_unit = req->gain_unit;
    acq->record_manual_gain = req->manual_gain;
    acq->record_ppm = req->ppm;
    acq->record_arfcn = req->arfcn;
    acq->record_carrier_offset_hz = req->carrier_offset_hz;
    snprintf(acq->record_technology, sizeof(acq->record_technology), "%s",
             req->technology ? req->technology : "");
    snprintf(acq->record_source, sizeof(acq->record_source), "%s",
             req->source ? req->source : "");
    snprintf(acq->record_tuner, sizeof(acq->record_tuner), "%s",
             req->tuner && req->tuner[0] ? req->tuner : "n/a (file playback)");
    snprintf(acq->record_started_at, sizeof(acq->record_started_at), "%s", started);
    acq->record_file = file;
    acq->record_bytes = 0;
    acq->record_error[0] = '\0';
    acq->record_short_blocks = 0;
    double seconds = req->seconds > 0.0 ? req->seconds
                                       : ACQUISITION_RECORD_BUTTON_SECONDS;
    acq->record_limit_bytes =
        (uint64_t)(seconds * (double)req->sample_rate *
                   (double)acq->record_bytes_per_pair);
    acq->recording = 1; /* the acquisition thread writes from here on */
    pthread_mutex_unlock(&acq->record_mutex);
    return 0;
}

/* Snapshot for the UI, which does not own this state. */
int acquisition_recording_status(struct acquisition *acq, uint64_t *bytes,
                                 char *path, size_t path_size) {
    pthread_mutex_lock(&acq->record_mutex);
    int active = acq->recording;
    if (bytes)
        *bytes = acq->record_bytes;
    if (path && path_size)
        snprintf(path, path_size, "%s", acq->record_path);
    pthread_mutex_unlock(&acq->record_mutex);
    return active;
}

void acquisition_recording_report(struct acquisition *acq,
                                  struct acquisition_recording *out) {
    double rate;

    pthread_mutex_lock(&acq->record_mutex);
    rate = (double)acq->record_sample_rate * (double)acq->record_bytes_per_pair;
    out->active = acq->recording;
    out->seconds = rate > 0.0 ? (double)acq->record_bytes / rate : 0.0;
    snprintf(out->path, sizeof(out->path), "%s", acq->record_path);
    snprintf(out->error, sizeof(out->error), "%s", acq->record_error);
    pthread_mutex_unlock(&acq->record_mutex);
}

void acquisition_refuse_recording(struct acquisition *acq, const char *why) {
    pthread_mutex_lock(&acq->record_mutex);
    if (!acq->recording) {
        acq->record_path[0] = '\0';
        acq->record_bytes = 0;
        snprintf(acq->record_error, sizeof(acq->record_error), "%s", why);
    }
    pthread_mutex_unlock(&acq->record_mutex);
}

void acquisition_stop_recording(struct acquisition *acq, const char *why) {
    pthread_mutex_lock(&acq->record_mutex);
    if (acq->record_file) {
        fprintf(stderr, "Recording %s stopped early at %.1f MB%s%s\n",
                acq->record_path, acq->record_bytes / 1e6,
                why ? ": " : "", why ? why : "");
        if (why && acq->record_short_blocks)
            snprintf(acq->record_error, sizeof(acq->record_error),
                     "stopped early: %s; %llu block(s) arrived short", why,
                     (unsigned long long)acq->record_short_blocks);
        else if (why)
            snprintf(acq->record_error, sizeof(acq->record_error),
                     "stopped early: %s", why);
        record_write_sidecar(acq, (double)acq->record_bytes /
                                  ((double)acq->record_sample_rate *
                                   (double)acq->record_bytes_per_pair));
        fclose(acq->record_file);
        acq->record_file = NULL;
        acq->recording = 0;
    }
    pthread_mutex_unlock(&acq->record_mutex);
}


/*
 * Everything the module needs before a worker can run: the recording mutex,
 * the block slot's mutex, and the condition a lossless publisher waits on.
 *
 * These used to be split -- this function made the recording mutex and the
 * caller made the slot's, in a different place in the startup sequence. One
 * function means the module owns its own lifecycle, and that a check can set
 * up an acquisition in one line rather than replicating the startup order.
 */
int acquisition_init(struct acquisition *acq) {
    int result = pthread_mutex_init(&acq->record_mutex, NULL);

    if (result != 0)
        return result;
    result = pthread_mutex_init(&acq->latest.mutex, NULL);
    if (result != 0) {
        pthread_mutex_destroy(&acq->record_mutex);
        return result;
    }
    result = pthread_cond_init(&acq->latest.drained, NULL);
    if (result != 0) {
        pthread_mutex_destroy(&acq->latest.mutex);
        pthread_mutex_destroy(&acq->record_mutex);
        return result;
    }
    iq_ring_init(&acq->ring, IQ_RING_DEFAULT_SECONDS);
    acq->mutex_ready = 1;
    return 0;
}

int acquisition_destroy(struct acquisition *acq) {
    int result = 0;
    int failed;

    acquisition_stop_recording(acq, NULL);
    iq_ring_free(&acq->ring);
    if (!acq->mutex_ready)
        return pthread_mutex_destroy(&acq->record_mutex);
    if ((failed = pthread_cond_destroy(&acq->latest.drained)) != 0)
        result = failed;
    if ((failed = pthread_mutex_destroy(&acq->latest.mutex)) != 0)
        result = failed;
    if ((failed = pthread_mutex_destroy(&acq->record_mutex)) != 0)
        result = failed;
    acq->mutex_ready = 0;
    return result;
}


void acquisition_set_lossless(struct acquisition *acq, int lossless) {
    pthread_mutex_lock(&acq->latest.mutex);
    acq->latest.lossless = lossless;
    pthread_mutex_unlock(&acq->latest.mutex);
}

int acquisition_attach_source(struct acquisition *acq,
                              struct device_session *source,
                              FILE *capture, uint32_t sample_rate,
                              unsigned bytes_per_pair,
                              const char *capture_path, int capture_loop) {
    if (!acq)
        return -1;
    if (bytes_per_pair == 0)
        bytes_per_pair = 2;
    /* Refuse rather than overrun. The block buffers are sized for
       SAMPLE_MAX_BYTES_PER_PAIR and a wider container would walk off them
       with nothing to say so. */
    if (bytes_per_pair > SAMPLE_MAX_BYTES_PER_PAIR) {
        fprintf(stderr,
                "Acquisition: %u bytes a pair, but blocks are sized for %d.\n",
                bytes_per_pair, SAMPLE_MAX_BYTES_PER_PAIR);
        return -1;
    }
    acq->source = source;
    acq->capture = capture;
    acq->sample_rate = sample_rate;
    acq->bytes_per_pair = bytes_per_pair;
    acq->capture_path = capture_path;
    acq->capture_loop = capture_loop;
    iq_ring_configure(&acq->ring, sample_rate, SAMPLE_FORMAT_U8, 127.5f,
                      0, 0, GAIN_UNIT_TENTHS_DB, 0, 0, NULL, NULL);
    return 0;
}
