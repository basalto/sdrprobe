#ifndef WIFI_STREAM_H
#define WIFI_STREAM_H

#include <stddef.h>
#include <stdint.h>

#include "tech/wifi_ofdm.h"

/*
 * Frames out of a run of samples that comes in pieces of any size.
 *
 * A piece is 6.55 ms and a frame can take five, so most pieces end inside one.
 * What is not settled is kept and joined to the next piece, and everything is
 * laid on a grid of the stream's own positions, so the same samples give the
 * same frames however they were cut.
 *
 * Each sample is looked at once. Where samples are missing the caller says so,
 * with wifi_stream_reset(), and whatever was open there is dropped.
 */

/* One stretch of air that was somebody's. `octets` and `trace` last as long
   as the call. */
struct wifi_heard {
    uint64_t at;             /* the stream position of its first sample */
    uint32_t pairs;          /* how long it was */
    enum wifi_format format;
    int rate_kbps;           /* 0 when its header was not read */
    int length;              /* octets, or 0 when its format does not say */
    int width_mhz;
    double offset_hz;
    float power;             /* mean |sample|^2, in the samples' own units */
    float snr_db;
    int read;                /* the check at its end passed */
    const uint8_t *octets;   /* `length` of them when read, or NULL */
    const struct wifi_trace *trace;     /* or NULL */
};

/* How a stretch of the channel was used, once it is all heard. */
#define WIFI_USE_PAIRS 2000000       /* a tenth of a second */
struct wifi_use {
    uint64_t at;
    float other;             /* share with energy in it and no frame found */
    float floor;             /* the quiet level it was held against */
};

/* How far each attempt got, since the last reset of the counts. */
struct wifi_funnel {
    uint64_t opened;         /* something repeated as a preamble does */
    uint64_t preambles;      /* and the known symbol, or code, followed */
    uint64_t signals;        /* and a signal field that could be one */
    uint64_t unread;         /* a newer format, by its own check */
    uint64_t failed;         /* read to the end, and the check did not pass */
    uint64_t read;
};

struct wifi_listener {
    void (*frame)(void *context, const struct wifi_heard *heard);
    void (*use)(void *context, const struct wifi_use *use);  /* may be NULL */
    void *context;
};

struct wifi_stream;

struct wifi_stream *wifi_stream_make(void);
void wifi_stream_free(struct wifi_stream *s);

/* Whether to look for 802.11b, which 5 GHz has none of. It is looked for until
   this says otherwise. */
void wifi_stream_look_for_b(struct wifi_stream *s, int on);

/* The samples after this do not follow on from the ones before. */
void wifi_stream_reset(struct wifi_stream *s);

/* `count` samples, the first at stream position `first`. */
void wifi_stream_feed(struct wifi_stream *s, const float *i, const float *q,
                      size_t count, uint64_t first,
                      const struct wifi_listener *to);

const struct wifi_funnel *wifi_stream_funnel(const struct wifi_stream *s);

#endif
