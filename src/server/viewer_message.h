#ifndef VIEWER_MESSAGE_H
#define VIEWER_MESSAGE_H

#include <stddef.h>
#include <stdint.h>

#include "model/adsb_view_model.h"
#include "model/calibration_view_model.h"
#include "model/fm_view_model.h"
#include "model/gps_view_model.h"
#include "model/gsm_view_model.h"
#include "model/lte_view_model.h"
#include "model/nr_view_model.h"
#include "model/wifi_view_model.h"
#include "model/scope_charts.h"
#include "model/scope_view_model.h"
#include "model/settings_view_model.h"
#include "model/srd_view_model.h"
#include "model/survey_view_model.h"
#include "model/tetra_view_model.h"
#include "server/viewer_stream.h"

/*
 * What each stream of the Viewer link says, from the view models. No socket
 * and no client in it: viewer_link.c carries what this writes.
 *
 * The view models decide and this spells them. A name crosses, never an
 * enum's number: that is what drew the survey's marks swapped for months
 * (`web-visualization/15`).
 */

/*
 * A binary message. Every field is little-endian, whatever this runs on.
 *
 *   offset  0  u8   protocol version (1)
 *   offset  1  u8   message type (the stream's row in viewer_stream.h)
 *   offset  2  u16  reserved, always 0
 *   offset  4  u32  tuning generation (ADR-0027)
 *   offset  8  u64  server monotonic timestamp, milliseconds
 *   offset 16  u32  bins: how many float32 make up one array
 *   offset 20  ...  one array, or two of the same length one after the other
 *
 * An array that is not on the receiver's own frequency grid says which range
 * it spans, in sixteen bytes more before the array:
 *
 *   offset 20  u64  lower_hz
 *   offset 28  u64  upper_hz
 *
 * The sound (`fm_sound`) has the same first 20 bytes, with frames for bins,
 * then its rate as a float32 and left and right by turns as signed 16-bit.
 */
#define VIEWER_LINK_PROTOCOL_VERSION 1
#define VIEWER_LINK_HEADER_BYTES 20
#define VIEWER_RANGE_HEADER_BYTES (VIEWER_LINK_HEADER_BYTES + 16)

/* `magnitude` is one array that starts with the block's minimum, mean and
   maximum, the receiver's largest magnitude and the block's length in ms. */
#define VIEWER_MAGNITUDE_FIGURES 5

/* The longest message of any stream: a spectrum at the longest transform,
   average and peak. */
#define VIEWER_STREAM_MESSAGE_MAX \
    (VIEWER_LINK_HEADER_BYTES + 2 * SDR_DSP_FFT_MAX * (int)sizeof(float))

/*
 * Everything a message can be made of. Only what the stream asked for reads
 * has to be set.
 */
struct viewer_models {
    const struct receiver_view_model *receiver;
    const struct scope_view_model *scope;
    const struct scope_charts *charts;
    const struct survey_view_model *survey;
    const struct survey_detail_view *survey_detail;
    const struct fm_view_model *fm;
    const struct gsm_view_model *gsm;
    const struct adsb_view_model *adsb;
    const struct tetra_view_model *tetra;
    const struct srd_view_model *srd;
    const struct lte_view_model *lte;
    const struct nr_view_model *nr;
    const struct wifi_view_model *wifi;
    const struct wifi_log_view *wifi_log;
    const struct settings_view_model *settings;
    const struct calibration_view_model *calibration;
    const struct gps_view_model *gps;
    /* Read by `gps_position` and by no other stream: a page is sent it only
       while it asks (ADR-0033). */
    const struct gps_position_view *gps_position;
    double server_cpu_percent;

    uint32_t tuning_generation;
    uint64_t now_ms;        /* the monotonic clock */
    double now_seconds;     /* the same clock, which log rows are on */
    double began_seconds;   /* and when the session did: a row says its time
                               since then */
};

/* `out` has not the room for it. */
#define VIEWER_MESSAGE_TOO_LONG (-1)

/*
 * The stream's next message into `out`. Its length, 0 when there is nothing
 * to say yet, or VIEWER_MESSAGE_TOO_LONG.
 *
 * A list that grows without a small bound stops at the last row that fits.
 * Three streams are not made here, and answer 0: the link's health and the
 * command results differ from one client to the next, and sound is a queue.
 */
long viewer_message_build(enum viewer_stream stream,
                          const struct viewer_models *models, uint8_t *out,
                          size_t cap);

#endif
