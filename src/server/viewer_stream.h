#ifndef VIEWER_STREAM_H
#define VIEWER_STREAM_H

#include <stddef.h>

/*
 * Every stream of the Viewer link, one row each: its name as `subscribe`
 * spells it, what paces it, how often when that is the clock, and the type
 * byte of its binary message, 0 for one that is JSON.
 *
 * The enum, the names, the pacing and the types all come from these rows, so
 * none of them can fall behind another. What the message holds is a case in
 * viewer_message.c. The page and scripts/viewer_client.py spell the names and
 * the types again, and those do have to be kept in step: a type byte, once
 * used, is the wire's.
 *
 * **What paces a stream.** Publishing queues into a slot and does not send, so
 * a stream published on every pass leaves select() always ready and the serve
 * loop never waits. Measured twice: 98.6% of a core for one `receiver_state`
 * subscriber, and 234216 survey messages in ten seconds against the block
 * rate's 15 a second.
 *
 * - ON_DATA: what a sample block produced. Never also on a timer, which would
 *   send the same numbers again.
 * - ON_TIME: what changes without a block, such as a panel somebody types in,
 *   and the analysis charts, which nobody reads at fifteen a second and which
 *   are subscribed to only while they show.
 * - ON_DEMAND: a reply, which the loop never publishes.
 */

/* A retune does not wait for the first, so it is how long a Viewer that has
   just connected waits to be told where the receiver is. A CPU figure is taken
   over the second. */
#define VIEWER_STATE_SECONDS 0.25
#define VIEWER_HEALTH_SECONDS 1.0
#define VIEWER_CHART_SECONDS 0.25
/* A day's charts in one message, and a clock that shows seconds. */
#define VIEWER_GPS_SECONDS 1.0

#define VIEWER_STREAMS(ROW)                                                    \
    ROW(SPECTRUM,          "spectrum",          ON_DATA,   0.0, 1)             \
    ROW(WATERFALL,         "waterfall",         ON_DATA,   0.0, 2)             \
    ROW(RECEIVER_STATE,    "receiver_state",    ON_TIME,                       \
        VIEWER_STATE_SECONDS, 0)                                               \
    ROW(LINK_HEALTH,       "link_health",       ON_TIME,                       \
        VIEWER_HEALTH_SECONDS, 0)                                              \
    ROW(COMMAND_RESULT,    "command_result",    ON_DEMAND, 0.0, 0)             \
    ROW(SURVEY_SPECTRUM,   "survey_spectrum",   ON_DATA,   0.0, 3)             \
    ROW(SURVEY_STATE,      "survey_state",      ON_DATA,   0.0, 0)             \
    ROW(FM_SPECTRUM,       "fm_spectrum",       ON_DATA,   0.0, 4)             \
    ROW(FM_STATE,          "fm_state",          ON_DATA,   0.0, 0)             \
    ROW(FM_AUDIO,          "fm_audio",          ON_TIME,                       \
        VIEWER_CHART_SECONDS, 5)                                               \
    ROW(FM_AUDIO_SPECTRUM, "fm_audio_spectrum", ON_TIME,                       \
        VIEWER_CHART_SECONDS, 6)                                               \
    ROW(FM_SCATTER,        "fm_scatter",        ON_TIME,                       \
        VIEWER_CHART_SECONDS, 7)                                               \
    ROW(GSM_STATE,         "gsm_state",         ON_DATA,   0.0, 0)             \
    ROW(GSM_CORR,          "gsm_corr",          ON_TIME,                       \
        VIEWER_CHART_SECONDS, 16)                                              \
    ROW(GSM_SOFT,          "gsm_soft",          ON_TIME,                       \
        VIEWER_CHART_SECONDS, 17)                                              \
    ROW(GSM_PHASE,         "gsm_phase",         ON_TIME,                       \
        VIEWER_CHART_SECONDS, 18)                                              \
    ROW(GSM_SCATTER,       "gsm_scatter",       ON_TIME,                       \
        VIEWER_CHART_SECONDS, 19)                                              \
    ROW(ADSB_STATE,        "adsb_state",        ON_DATA,   0.0, 0)             \
    ROW(ADSB_LANDSCAPE,    "adsb_landscape",    ON_TIME,                       \
        VIEWER_CHART_SECONDS, 12)                                              \
    ROW(ADSB_CONFIDENCE,   "adsb_confidence",   ON_TIME,                       \
        VIEWER_CHART_SECONDS, 13)                                              \
    ROW(ADSB_ENVELOPE,     "adsb_envelope",     ON_TIME,                       \
        VIEWER_CHART_SECONDS, 14)                                              \
    ROW(ADSB_SCATTER,      "adsb_scatter",      ON_TIME,                       \
        VIEWER_CHART_SECONDS, 15)                                              \
    ROW(TETRA_STATE,       "tetra_state",       ON_DATA,   0.0, 0)             \
    ROW(TETRA_SCATTER,     "tetra_scatter",     ON_TIME,                       \
        VIEWER_CHART_SECONDS, 8)                                               \
    ROW(TETRA_PROFILE,     "tetra_profile",     ON_TIME,                       \
        VIEWER_CHART_SECONDS, 9)                                               \
    ROW(SRD_STATE,         "srd_state",         ON_DATA,   0.0, 0)             \
    ROW(SRD_ENVELOPE,      "srd_envelope",      ON_TIME,                       \
        VIEWER_CHART_SECONDS, 10)                                              \
    ROW(SRD_CHIPS,         "srd_chips",         ON_TIME,                       \
        VIEWER_CHART_SECONDS, 11)                                              \
    ROW(LTE_STATE,         "lte_state",         ON_DATA,   0.0, 0)             \
    ROW(NR_STATE,          "nr_state",          ON_DATA,   0.0, 0)             \
    ROW(LTE_PSS,           "lte_pss",           ON_TIME,                       \
        VIEWER_CHART_SECONDS, 20)                                              \
    ROW(LTE_SSS,           "lte_sss",           ON_TIME,                       \
        VIEWER_CHART_SECONDS, 21)                                              \
    ROW(LTE_CHANNEL,       "lte_channel",       ON_TIME,                       \
        VIEWER_CHART_SECONDS, 22)                                              \
    ROW(LTE_PORTS,         "lte_ports",         ON_TIME,                       \
        VIEWER_CHART_SECONDS, 23)                                              \
    ROW(LTE_SCATTER,       "lte_scatter",       ON_TIME,                       \
        VIEWER_CHART_SECONDS, 24)                                              \
    ROW(NR_PSS,            "nr_pss",            ON_TIME,                       \
        VIEWER_CHART_SECONDS, 28)                                              \
    ROW(NR_SSS,            "nr_sss",            ON_TIME,                       \
        VIEWER_CHART_SECONDS, 29)                                              \
    ROW(NR_CHANNEL,        "nr_channel",        ON_TIME,                       \
        VIEWER_CHART_SECONDS, 30)                                              \
    ROW(NR_INDEX,          "nr_index",          ON_TIME,                       \
        VIEWER_CHART_SECONDS, 31)                                              \
    ROW(NR_SCATTER,        "nr_scatter",        ON_TIME,                       \
        VIEWER_CHART_SECONDS, 32)                                              \
    ROW(WIFI_STATE,        "wifi_state",        ON_TIME,                       \
        VIEWER_STATE_SECONDS, 0)                                               \
    ROW(WIFI_LOG,          "wifi_log",          ON_TIME,                       \
        VIEWER_STATE_SECONDS, 0)                                               \
    ROW(WIFI_SCATTER,      "wifi_scatter",      ON_TIME,                       \
        VIEWER_CHART_SECONDS, 33)                                              \
    ROW(WIFI_CHANNEL,      "wifi_channel",      ON_TIME,                       \
        VIEWER_CHART_SECONDS, 34)                                              \
    ROW(MAGNITUDE,         "magnitude",         ON_DATA,   0.0, 25)            \
    ROW(SCATTER,           "scatter",           ON_DATA,   0.0, 26)            \
    ROW(FM_SOUND,          "fm_sound",          ON_DATA,   0.0, 27)            \
    ROW(SETTINGS_STATE,    "settings_state",    ON_TIME,                       \
        VIEWER_STATE_SECONDS, 0)                                               \
    ROW(CAL_STATE,         "cal_state",         ON_TIME,                       \
        VIEWER_STATE_SECONDS, 0)                                               \
    ROW(GPS_STATE,         "gps_state",         ON_TIME,                       \
        VIEWER_GPS_SECONDS, 0)                                                 \
    ROW(GPS_POSITION,      "gps_position",      ON_TIME,                       \
        VIEWER_GPS_SECONDS, 0)

enum viewer_stream {
#define VIEWER_STREAM_ROW(id, name, pacing, seconds, type) VIEWER_STREAM_##id,
    VIEWER_STREAMS(VIEWER_STREAM_ROW)
#undef VIEWER_STREAM_ROW
    VIEWER_STREAM_COUNT
};

enum viewer_stream_pacing {
    VIEWER_PACED_ON_DATA,
    VIEWER_PACED_ON_TIME,
    VIEWER_PACED_ON_DEMAND
};

struct viewer_stream_info {
    const char *name;
    enum viewer_stream_pacing pacing;
    double seconds;             /* between two, when the clock paces it */
    int message_type;           /* 0 for JSON */
};

/* The stream's row, or NULL for a number that is not a stream. */
static inline const struct viewer_stream_info *
viewer_stream_info(enum viewer_stream stream) {
    static const struct viewer_stream_info rows[] = {
#define VIEWER_STREAM_ROW(id, name, pacing, seconds, type)                     \
        { name, VIEWER_PACED_##pacing, seconds, type },
        VIEWER_STREAMS(VIEWER_STREAM_ROW)
#undef VIEWER_STREAM_ROW
    };

    if ((int)stream < 0 || (int)stream >= VIEWER_STREAM_COUNT)
        return NULL;
    return &rows[stream];
}

/*
 * The longest name, and the room for all of them with spaces between, which is
 * what the debug log says a Viewer subscribed to. `check-viewer-link` holds
 * every name to it.
 */
#define VIEWER_STREAM_NAME_MAX 20
#define VIEWER_SUBSCRIPTION_SUMMARY_MAX                                        \
    (VIEWER_STREAM_COUNT * (VIEWER_STREAM_NAME_MAX + 1) + 1)

#endif
