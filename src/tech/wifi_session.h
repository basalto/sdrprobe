#ifndef WIFI_SESSION_H
#define WIFI_SESSION_H

#include <stddef.h>
#include <stdint.h>

#include "tech/wifi_frame.h"
#include "tech/wifi_stream.h"

/*
 * What has been heard of WiFi in this run: the networks, the devices, the last
 * frames, and how the channel is used. In memory only.
 *
 * What is in here names other people's networks and devices. It may go to the
 * browser, and to a file by a button. It may not go to the debug log, and not
 * to a report unless a flag asks (docs/adr/0033-*).
 */

#define WIFI_NETWORKS_MAX 128
#define WIFI_DEVICES_MAX 256
#define WIFI_LOG_MAX 500
#define WIFI_ASKED_MAX 4
/* The longest management frame there is, without its check. */
#define WIFI_KEPT_MAX 2400

struct wifi_known_network {
    uint8_t address[WIFI_ADDRESS_OCTETS];
    int described;           /* a beacon or a probe response was read */
    struct wifi_network says;        /* a hidden one may have told its name */
    uint32_t frames;
    double last;             /* when it was last heard, in seconds */
    float level_dbfs;        /* of one it sent; nothing when it sent none */
    int heard_on;            /* the channel the receiver was on */
};

/* The one it names, or where it was heard when it names none. */
static inline int wifi_network_channel(const struct wifi_known_network *n) {
    return n->described && n->says.channel ? n->says.channel : n->heard_on;
}

/* Anything with an address that is not an access point's. */
struct wifi_known_device {
    uint8_t address[WIFI_ADDRESS_OCTETS];
    int has_network;
    uint8_t network[WIFI_ADDRESS_OCTETS];
    uint32_t frames;         /* that it sent */
    uint32_t sent_to;        /* that were for it */
    double last;
    float level_dbfs;        /* of one it sent; nothing when it sent none */
    uint8_t asked[WIFI_ASKED_MAX][WIFI_NAME_MAX];
    uint8_t asked_length[WIFI_ASKED_MAX];
    int asked_count;
};

struct wifi_log_entry {
    double at;
    enum wifi_format format;
    int rate_kbps;           /* 0 for a frame whose header was not read */
    int length;              /* octets, its check included; 0 if not known */
    uint32_t air_us;
    float level_dbfs;
    int channel;             /* the receiver's */
    int believed;            /* `frame` is filled in */
    struct wifi_frame frame;
    /* The frame as far as it was read, which is its header, or all of one
       that is addressed to anybody. */
    int kept_length;
    uint8_t kept[WIFI_KEPT_MAX];
};

/* Who the air belongs to. */
enum wifi_share {
    WIFI_SHARE_MANAGEMENT,
    WIFI_SHARE_CONTROL,
    WIFI_SHARE_DATA,
    WIFI_SHARE_UNREAD,       /* a newer format */
    WIFI_SHARE_FAILED,       /* a frame whose check did not pass */
    WIFI_SHARE_OTHER,        /* energy, and no frame found in it */
    WIFI_SHARE_COUNT
};

static inline const char *wifi_share_name(enum wifi_share share) {
    switch (share) {
    case WIFI_SHARE_MANAGEMENT: return "management";
    case WIFI_SHARE_CONTROL: return "control";
    case WIFI_SHARE_DATA: return "data";
    case WIFI_SHARE_UNREAD: return "header not read";
    case WIFI_SHARE_FAILED: return "check failed";
    case WIFI_SHARE_OTHER: return "no frame found";
    case WIFI_SHARE_COUNT: break;
    }
    return "unknown";
}

struct wifi_session;

struct wifi_session *wifi_session_make(void);
void wifi_session_free(struct wifi_session *s);

/* Samples from here on are from this channel, and levels are against
   `full_scale`. What is known stays; the channel's use begins again. */
void wifi_session_tuned(struct wifi_session *s, int channel,
                        float full_scale);

/* `count` samples at 20 MS/s, the first at stream position `first` and received
   at `seconds`. */
void wifi_session_feed(struct wifi_session *s, const float *i, const float *q,
                       size_t count, uint64_t first, double seconds);

/* Samples that were passed by because this could not keep up. */
void wifi_session_skipped(struct wifi_session *s, uint64_t pairs);
/* Samples that never came, and nobody knows how many. */
void wifi_session_gap(struct wifi_session *s);

int wifi_session_networks(const struct wifi_session *s);
const struct wifi_known_network *
wifi_session_network(const struct wifi_session *s, int index);
const struct wifi_known_network *
wifi_session_find(const struct wifi_session *s, const uint8_t *address);
int wifi_session_devices(const struct wifi_session *s);
const struct wifi_known_device *
wifi_session_device(const struct wifi_session *s, int index);

/* The log, the newest first. */
int wifi_session_logged(const struct wifi_session *s);
const struct wifi_log_entry *wifi_session_entry(const struct wifi_session *s,
                                                int back);

struct wifi_totals {
    uint64_t logged;                 /* since the session was made */
    uint64_t dropped_networks, dropped_devices;      /* their table was full */
    uint64_t gaps;
    double heard_seconds, skipped_seconds;
    /* Of the last seconds on this channel; negative before there is any. */
    float share[WIFI_SHARE_COUNT];
    int kinds[WIFI_KIND_COUNT];
    struct wifi_funnel funnel;
};
void wifi_session_totals(const struct wifi_session *s, struct wifi_totals *out);

/* What the last frame looked like, a few times a second; NULL before there is
   one. The points are in no order, so nothing can be read out of them. */
struct wifi_look {
    enum wifi_format format;
    int rate_kbps;
    float snr_db;
    double offset_hz;
    struct wifi_trace trace;
};
const struct wifi_look *wifi_session_look(const struct wifi_session *s);

#endif
