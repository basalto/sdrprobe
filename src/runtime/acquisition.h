#ifndef ACQUISITION_H
#define ACQUISITION_H

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>

#include "runtime/device_backend.h"
#include "core/device_profile.h"
#include "core/iq_ring.h"

/*
 * Deliberately dump1090's block, so timing matches it -- and it is **131072
 * pairs**, not 262144 bytes.
 *
 * Those were the same number for as long as this program had one sample
 * container, and `.scratch/device-model/issues/09-*` is where they stopped
 * being. A block defined in bytes covers half as much signal on a four-byte
 * format, and that is not free: measured over `build/testfiles16/`, LTE paid
 * 55% more processing time for twice as many half-length blocks, and
 * `gsm_arfcn_69` read two broadcast messages where it read seven, because
 * `gsm_read_broadcast()` needs four bursts *after* the SCH and inside one
 * block.
 *
 * So the pair count is the invariant and the byte count follows from the
 * container. Every float array in `struct app` is sized by this, and every
 * block delivers exactly this many pairs whatever the device.
 */
#define SAMPLE_BLOCK_PAIRS 131072

/* Widest container acquisition will carry: u8 is 2, s16 is 4. CF32 would need
   8 and nothing produces one -- `sdr_dsp_convert_iq` refuses it -- so the
   buffers do not pay for it and `acquisition_attach_source` refuses anything
   wider rather than overrunning them. */
#define SAMPLE_MAX_BYTES_PER_PAIR 4
#define SAMPLE_BLOCK_BYTES_MAX (SAMPLE_BLOCK_PAIRS * SAMPLE_MAX_BYTES_PER_PAIR)

/* The 8-bit block, which is what an RTL-SDR delivers and what the librtlsdr
   async read is asked for. Not the size of a block in general. */
#define SAMPLE_BLOCK_BYTES (SAMPLE_BLOCK_PAIRS * 2)

/* Long enough for captures/<name>.bin plus a timestamp. */
#define ACQUISITION_PATH_MAX 256

/* Deliberately dump1090's block size. */

/*
 * Getting samples off the receiver, and out to a file.
 *
 * A worker thread reads 256 KB blocks and hands the newest one to the renderer
 * through a single overwriteable slot -- freshness over continuity, which
 * ADR-0002 explains. Recording tees off the acquisition side rather than the
 * consumed side precisely because that slot drops blocks.
 *
 * This file knows nothing about struct app. What it needs from the rest of the
 * program -- the device handle, the playback file, the sample rate -- is
 * handed to it when acquisition starts.
 */

struct latest_block {
    unsigned char data[SAMPLE_BLOCK_BYTES_MAX];
    uint32_t len;
    double ended_at;
    uint64_t first_pair;
    uint64_t generation;
    uint64_t published_blocks;
    uint64_t processed_blocks;
    uint64_t overwritten_blocks;
    uint64_t malformed_blocks;
    int ready;
    int worker_done;
    int worker_failed;
    int worker_reading;
    int stop;
    /* Off by default: a slow renderer drops blocks rather than lagging behind
       the receiver (ADR-0002). Set only for file playback that is being read
       by a script, where dropping a block silently changes the answer. */
    int lossless;
    char worker_error[160];
    pthread_mutex_t mutex;
    /* Signalled when the slot is emptied; only a lossless publisher waits. */
    pthread_cond_t drained;
};

struct slot_snapshot {
    uint64_t published_blocks;
    uint64_t processed_blocks;
    uint64_t overwritten_blocks;
    uint64_t malformed_blocks;
    int worker_done;
    int worker_failed;
    char worker_error[160];
};

#define PEAK_DECAY_DB_PER_SECOND 20.0f
/* PHYSICAL_MAGNITUDE_MAX was here: 127.5 root two, an 8-bit number beside a
   block size. It is a fact about the sample container, so it moved to
   device_magnitude_max() in device_profile.h. */
/* The spectrum chart's ceiling, in dB relative to **whatever the device
   profile says full scale is** -- which is what it has always meant, since
   sdr_dsp_spectrum() divides by that number before taking the transform. It
   stays a display constant here because it is a choice about the chart, not a
   fact about the receiver: six dB of headroom above the rail looks right at
   any full scale. */
#define SPECTRUM_TOP_DBFS 6.0f
/* The calibration constants and the stability gate live in a header that
   depends on nothing, so they can be checked alone (ADR-0012). */
#include "runtime/calibration_gate.h"
/* The band scan's step plan and its channel choice live beside the same
   argument, in scan_plan.h. */
#include "runtime/scan_plan.h"
#define DRIFT_CHECK_INTERVAL_SECONDS 300.0
#define DRIFT_CHECK_SETTLE_SECONDS 2.0
#define DRIFT_CHECK_MEASURE_SECONDS 3.0
#define DRIFT_MAX_PPM 2.0
#define DRIFT_MIN_MEASUREMENTS 8
#define DRIFT_RECENT 64
/* The same question asked of a GPS's pulse, one reading for each look at the
   clock (receiver_clock.h): judged from three, over the last minute. */
#define PULSE_DRIFT_MIN_READINGS 3
#define PULSE_DRIFT_RECENT 12


/*
 * What acquisition owns.
 *
 * The single overwriteable slot the worker hands blocks through (ADR-0002),
 * the worker itself, and the raw-I/Q recording that tees off the same path.
 * Nothing outside acquisition reads these; the device handle and the tuning
 * stay in struct app, because settings and calibration adjust them too.
 */
struct acquisition {
    struct latest_block latest;
    uint64_t capture_bytes;
    pthread_t worker;
    int mutex_ready;
    int worker_started;
    unsigned char raw[SAMPLE_BLOCK_BYTES_MAX];
    unsigned char file_block[SAMPLE_BLOCK_BYTES_MAX];
    uint32_t raw_len;
    /* When the last sample of `raw` arrived, in seconds: this machine's clock
       for a receiver and the place in the recording for a file. Blocks are
       dropped by design, so counting them does not say when one was on air. */
    double raw_ended_at;
    /* The stream position of its first sample, counted by the worker over
       every block including the dropped ones. It jumps by
       ACQUISITION_BREAK_PAIRS where the samples do not follow on: a worker
       starting, a retune, a recording going round, samples the receiver
       lost. */
    uint64_t raw_first_pair;
    uint64_t stream_pairs;  /* the next block's, under latest.mutex */
    uint64_t settle_bytes;  /* not yet worth keeping, under record_mutex */
    uint64_t consumed_generation;
    pthread_mutex_t record_mutex;
    FILE *record_file;
    int recording;
    uint64_t record_bytes;
    uint64_t record_limit_bytes;
    uint64_t record_short_blocks;
    char record_path[256];
    /* What was wrong with the last recording, or empty. */
    char record_error[96];
    uint32_t record_frequency_hz;
    uint32_t record_sample_rate;
    int record_gain_tenths;      /* value in record_gain_unit, not always tenths */
    enum gain_unit record_gain_unit;
    int record_manual_gain;
    double record_ppm;
    int record_arfcn;
    double record_carrier_offset_hz;
    char record_technology[16];
    enum sample_format record_format;
    float record_full_scale;
    unsigned record_bytes_per_pair;
    char record_source[320];
    char record_tuner[32];
    char record_started_at[32];
    struct iq_ring ring;

    /* Borrowed for the worker's lifetime; struct app owns these. Acquisition
       reads from them, settings and calibration retune them. */
    struct device_session *source;
    FILE *capture;
    uint32_t sample_rate;
    unsigned bytes_per_pair;
    const char *capture_path;
    int capture_loop;       /* 0 = stop at the end instead of wrapping */
};

/* Longer than anything here remembers: over six days at 2 MS/s. */
#define ACQUISITION_BREAK_PAIRS (UINT64_C(1) << 40)

/* What a capture's sidecar records about the tuning it was taken at. The
   caller supplies it because acquisition does not know how the receiver is
   tuned; it only knows what arrived. */
struct acquisition_record_request {
    uint32_t frequency_hz;
    uint32_t sample_rate;
    int gain_tenths;        /* value in gain_unit; the field name is historical */
    enum gain_unit gain_unit;
    int manual_gain;
    double ppm;
    int arfcn;              /* 0 when not tuned via the GSM view */
    double carrier_offset_hz;
    /* Which technology the capture was taken for ("gsm", "adsb"). The reader
       of a raw .bin cannot tell from the samples, and the GSM fields below
       being absent says only that no channel was selected. */
    const char *technology;
    const char *source;
    const char *tuner;
    /* How long to record for. The buttons pass
       ACQUISITION_RECORD_BUTTON_SECONDS; --record-seconds passes its own. */
    double seconds;
    /* What a byte in the .bin means. The sidecar used to say this in prose
       and it was true of every capture that existed; a second receiver makes
       it a fact about the run, so it comes from the device's profile and the
       sidecar carries the number rather than the sentence. */
    enum sample_format format;
    float full_scale;
};

/* What the Record buttons capture. Long enough for a GSM multiframe and for
   Mode S traffic to show up, short enough to keep a test capture in the tens
   of megabytes. */
#define ACQUISITION_RECORD_BUTTON_SECONDS 2.0

/* Hand acquisition the source to read from. Must be called before starting a
   worker: these handles are borrowed, and nothing else sets them. */
/* `bytes_per_pair` is the source's, from its device profile. It is what
   playback paces by: a block is a fixed number of *bytes*, so how much time it
   represents depends on the container, and pacing by a hardcoded two runs a
   four-byte capture at twice real time. */
/* `bytes_per_pair` is the source's, from its device profile, and it is how
   many bytes a block is read as: a block is SAMPLE_BLOCK_PAIRS pairs, so it
   is that many times this. Returns 0, or negative if the container is wider
   than SAMPLE_MAX_BYTES_PER_PAIR, which the buffers cannot hold. */
int acquisition_attach_source(struct acquisition *acq,
                              struct device_session *source,
                              FILE *capture, uint32_t sample_rate,
                              unsigned bytes_per_pair,
                              const char *capture_path, int capture_loop);

/* Bytes one block occupies on this source: SAMPLE_BLOCK_PAIRS pairs at this
   container's width. The pair count is the constant; the byte count is not. */
static inline size_t acquisition_block_bytes(const struct acquisition *acq) {
    unsigned width = (acq && acq->bytes_per_pair) ? acq->bytes_per_pair : 2;
    return (size_t)SAMPLE_BLOCK_PAIRS * width;
}

/* Deliver every block instead of overwriting the slot: the worker waits for
   the consumer to take one before publishing the next. For *file playback
   only* -- a live receiver must never be made to wait, because the callback
   blocking stalls the USB stream and loses samples for real. With it set, the
   file worker also stops pacing to real time: nothing is watching, and the
   consumer sets the rate.

   This is what makes a headless decode deterministic. Without it, the same
   capture decodes a different number of frames on a loaded machine than on an
   idle one, and a check that asserts on the count is a coin toss (ADR-0012,
   layer 2). Call before starting the worker. */
void acquisition_set_lossless(struct acquisition *acq, int lossless);

void publish_block(struct acquisition *acq, const unsigned char *data,
                   uint32_t len);
int consume_latest(struct acquisition *acq, struct slot_snapshot *snapshot);
/* Where the next block will begin, as `raw_first_pair` counts it. Two readings
   ACQUISITION_BREAK_PAIRS or more apart have a break between them. */
uint64_t acquisition_stream_position(struct acquisition *acq);
void *receiver_worker(void *arg);
void *file_worker(void *arg);
void receiver_callback(void *ctx, const uint8_t *buffer, uint32_t len);
int worker_stop_requested(struct acquisition *acq);
void request_worker_stop(struct acquisition *acq);

/*
 * The receiver was just retuned with its worker running. Keep nothing until
 * the block being filled has gone and `settle_seconds` more have followed it:
 * neither the recording, which waits and is still full length, nor the ring.
 * The block slot is not held up.
 *
 * Measured on the B210, 2026-12-28, recording straight after a retune: a
 * 3 MHz step opened with up to 50 ms of the old tuning and then 3.5 ms of
 * zeros, a 344 MHz step with 10 to 63 ms of zeros.
 */
void acquisition_wait_out(struct acquisition *acq, double settle_seconds);

/* Recording. start returns 0 on success; the worker closes the file itself
   when the limit is reached and writes the sidecar beside it. */
int acquisition_start_recording(struct acquisition *acq, const char *path,
                                const struct acquisition_record_request *req);
int acquisition_recording_status(struct acquisition *acq, uint64_t *bytes,
                                 char *path, size_t path_size);

/* The recording under way, or the last one: `path` is empty when there has
   been none, and `error` when nothing was wrong with it. */
struct acquisition_recording {
    int active;
    double seconds;
    char path[ACQUISITION_PATH_MAX];
    char error[96];
};
void acquisition_recording_report(struct acquisition *acq,
                                  struct acquisition_recording *out);

/* Say why a recording was not started. The report then has a reason and no
   path; does nothing while one is under way. */
void acquisition_refuse_recording(struct acquisition *acq, const char *why);


/* Lifecycle: the recording mutex, the block slot's mutex, and the condition a
   lossless publisher waits on. Call init before anything else here, and
   destroy after the worker has been joined -- it returns the first error it
   met, or 0. */
int acquisition_init(struct acquisition *acq);
int acquisition_destroy(struct acquisition *acq);
/* End a recording early, writing its sidecar for what there is. `why` is
   reported as "stopped early: <why>"; NULL leaves the report clean. Does
   nothing when nothing is recording. */
void acquisition_stop_recording(struct acquisition *acq, const char *why);

#endif
