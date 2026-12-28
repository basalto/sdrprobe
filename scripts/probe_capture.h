#ifndef PROBE_CAPTURE_H
#define PROBE_CAPTURE_H

/*
 * How a diagnostic in scripts/ reads a capture: the sidecar for the container,
 * and the program's own sample seam for the floats.
 *
 * Every probe used to assume the house 8-bit format, some through a built-in
 * RTL-SDR profile and some by spelling the conversion out. Given a 16-bit
 * capture they read twice as many pairs of noise and printed a confident
 * report over it: a GSM carrier 22.7 dB up came back as "no carrier"
 * (.scratch/device-model/issues/15-*). A capture with no sidecar, or one that
 * does not name its format, is still 8-bit, which is what the program does.
 *
 * sdr_dsp_convert_iq() is the only byte-to-float seam, and it refuses a NULL
 * magnitude array by returning no pairs, which from outside looks exactly like
 * an empty capture. probe_capture_read() takes care of that.
 */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "core/capture_sidecar.h"
#include "core/device_profile.h"
#include "core/sdr_dsp.h"
#include "runtime/acquisition.h"

#define PROBE_CAPTURE_CHUNK_PAIRS 65536

/* What `path` holds. Returns 0, or -1 having said why it cannot be read. */
static inline int probe_capture_profile(const char *path, double rate_hz,
                                        struct device_profile *out) {
    struct capture_sidecar sidecar;

    if (capture_sidecar_read(path, &sidecar) < 0) {
        fprintf(stderr, "%s: the sidecar names a sample format but no full "
                        "scale\n", path);
        return -1;
    }
    if (sidecar.format != SAMPLE_FORMAT_U8 &&
        sidecar.format != SAMPLE_FORMAT_S16) {
        fprintf(stderr, "%s: unsupported sample format\n", path);
        return -1;
    }
    *out = device_profile_capture(path, sidecar.format, sidecar.full_scale,
                                  0.0, (unsigned)rate_hz);
    return 0;
}

/* `path` open at its first pair and `out` filled in, or NULL having said why. */
static inline FILE *probe_capture_open(const char *path, double rate_hz,
                                       struct device_profile *out) {
    FILE *file;

    if (probe_capture_profile(path, rate_hz, out) < 0)
        return NULL;
    file = fopen(path, "rb");
    if (!file)
        perror(path);
    return file;
}

/*
 * Up to `pairs` pairs from where the file stands, in the device's own counts
 * with the DC offset left in, as the program's own sample arrays carry them.
 * `magnitude_out` may be NULL. Returns how many; short only at the end.
 */
static inline size_t probe_capture_read(FILE *file,
                                        const struct device_profile *device,
                                        float *i_out, float *q_out,
                                        float *magnitude_out, size_t pairs) {
    static unsigned char raw[PROBE_CAPTURE_CHUNK_PAIRS *
                             SAMPLE_MAX_BYTES_PER_PAIR];
    static float unwanted[PROBE_CAPTURE_CHUNK_PAIRS];
    size_t count = 0;

    while (count < pairs) {
        size_t want = pairs - count, got;

        if (want > PROBE_CAPTURE_CHUNK_PAIRS)
            want = PROBE_CAPTURE_CHUNK_PAIRS;
        got = fread(raw, device->bytes_per_pair, want, file);
        if (!got)
            break;
        if (sdr_dsp_convert_iq(device, raw, got * device->bytes_per_pair,
                               i_out + count, q_out + count,
                               magnitude_out ? magnitude_out + count : unwanted,
                               got) != got) {
            fprintf(stderr, "the sample seam refused %zu pairs\n", got);
            exit(2);
        }
        count += got;
    }
    return count;
}

/* Counts to fractions of full scale, for a tool that prints a level. */
static inline void probe_capture_normalise(const struct device_profile *device,
                                           float *i, float *q, size_t pairs) {
    size_t n;

    for (n = 0; n < pairs; n++) {
        i[n] /= device->full_scale;
        q[n] /= device->full_scale;
    }
}

/* How many whole pairs the file holds, leaving it at the start. 0, having said
   why, if it cannot be measured. */
static inline size_t probe_capture_pairs(FILE *file,
                                         const struct device_profile *device) {
    long size;

    if (fseek(file, 0, SEEK_END) != 0 || (size = ftell(file)) < 0) {
        perror("cannot measure the capture");
        return 0;
    }
    rewind(file);
    return (size_t)size / device->bytes_per_pair;
}

/* "Unsigned 8-bit", for a tool that says what it converted. */
static inline const char *
probe_capture_format_name(const struct device_profile *device) {
    return device->format == SAMPLE_FORMAT_S16 ? "Signed 16-bit"
                                               : "Unsigned 8-bit";
}

#endif /* PROBE_CAPTURE_H */
