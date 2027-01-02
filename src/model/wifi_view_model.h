#ifndef WIFI_VIEW_MODEL_H
#define WIFI_VIEW_MODEL_H

#include <stdint.h>

#include "tech/wifi_channel.h"
#include "tech/wifi_scan_session.h"
#include "tech/wifi_session.h"

/*
 * What the WiFi screen says, as plain data: the networks, the devices, how the
 * channel is used, and the last frames.
 *
 * All of it names other people's networks and devices. It is for the page and
 * for nothing that gets kept: not a log, not a committed picture
 * (docs/adr/0033-*). A name is whatever somebody sent, as text
 * (wifi_name_text()), and never markup.
 */

/* What the view cannot know about itself, gathered by the caller. */
struct wifi_view_context {
    int receiver_mode;
    int listening;
    int channel;             /* the one chosen */
    int on;                  /* and where the receiver is, in a scan too */
    int elsewhere, starved;
    const char *problem;     /* why it is not listening, or empty */
    const char *notice;      /* what came of a save, or empty */
    const struct wifi_scan_session *scan;
    int channel_count;       /* of the band */
    int channels[WIFI_CHANNELS_MAX];
    enum wifi_band band, bands[2];
    int band_count;
    double now;
};

#define WIFI_VIEW_TEXT 40

/* What else a network says, a value each and always all of them. */
enum wifi_view_fact {
    WIFI_FACT_WIDTH,
    WIFI_FACT_BEACON,
    WIFI_FACT_RATES,
    WIFI_FACT_COUNTRY,
    WIFI_FACT_STATIONS,
    WIFI_FACT_LOAD,
    WIFI_FACT_FRAMES,
    WIFI_FACT_COUNT
};
static inline const char *wifi_view_fact_name(enum wifi_view_fact fact) {
    static const char *const names[WIFI_FACT_COUNT] = {
        [WIFI_FACT_WIDTH] = "Width",
        [WIFI_FACT_BEACON] = "Beacon every",
        [WIFI_FACT_RATES] = "Basic rates",
        [WIFI_FACT_COUNTRY] = "Country",
        [WIFI_FACT_STATIONS] = "Devices, it says",
        [WIFI_FACT_LOAD] = "Channel busy, it says",
        [WIFI_FACT_FRAMES] = "Frames heard",
    };

    return (unsigned)fact < WIFI_FACT_COUNT ? names[fact] : "?";
}

struct wifi_view_network {
    char address[18];
    /* Its name, or why there is none, which `named` tells apart. */
    char name[WIFI_NAME_TEXT_MAX];
    int named;
    int channel;
    const char *security;
    int has_level;           /* it was heard, and not only spoken to */
    float level_dbfs;
    int seconds_ago;
    char fact[WIFI_FACT_COUNT][WIFI_VIEW_TEXT];
};

struct wifi_view_device {
    char address[18];
    int random;              /* an address it made up, which does not last */
    int network;             /* a row of the networks, or -1 */
    uint32_t frames, sent_to;
    int has_level;
    float level_dbfs;
    int seconds_ago;
    char asked[WIFI_ASKED_MAX][WIFI_NAME_TEXT_MAX];
    int asked_count;
};

struct wifi_view_model {
    int scanning;
    int can_move;            /* to another channel, or along them all */
    int can_save;
    int channel;
    int channel_count;
    int channels[WIFI_CHANNELS_MAX];
    enum wifi_band band, bands[2];      /* the one it is in, of those there are */
    int band_count;
    /* One sentence, and whether it is bad news. */
    char note[240];
    int warning;
    char notice[240];
    char full[160];          /* which tables dropped something, or empty */

    int network_count;
    struct wifi_view_network network[WIFI_NETWORKS_MAX];
    int device_count;
    struct wifi_view_device device[WIFI_DEVICES_MAX];

    int have_use;
    float percent[WIFI_SHARE_COUNT];
    char use[80];

    struct wifi_funnel funnel;
    char look[96];           /* the frame the charts are of */
    int points, carriers;
    float point_i[WIFI_TRACE_POINTS], point_q[WIFI_TRACE_POINTS];
    float channel_db[WIFI_CARRIERS];
};

void wifi_view_model_build(const struct wifi_session *session,
                           const struct wifi_view_context *context,
                           struct wifi_view_model *out);

/* As many frames as one message has. Four messages a second make 800 frames;
   a channel can be busier, and then the oldest are passed by and counted. */
#define WIFI_VIEW_ROWS 200

struct wifi_view_row {
    uint64_t number;         /* counted from the first of the run */
    double at;
    const char *kind;
    char from[18], to[18];   /* empty when the frame does not say */
    char name[WIFI_NAME_TEXT_MAX];   /* of the network, or the one asked for */
    char rate[WIFI_VIEW_TEXT];
    int length;              /* 0 when it is not known */
    float level_dbfs;
    int channel;
};

/* Outlives the message, since what was passed by is since the last one. */
struct wifi_log_view {
    int count;
    struct wifi_view_row row[WIFI_VIEW_ROWS];    /* the newest first */
    uint64_t logged, passed_by;
    double built;
    char note[120];
};

void wifi_log_view_build(const struct wifi_session *session, double now,
                         struct wifi_log_view *view);

#endif
