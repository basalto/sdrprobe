#ifndef WIFI_PHY_H
#define WIFI_PHY_H

#include <stddef.h>
#include <stdint.h>

/*
 * What both WiFi receivers hand over: a frame as octets, how it was sent and
 * what it looked like. wifi_ofdm.h reads 802.11a/g and wifi_dsss.h 802.11b,
 * both at 20 MS/s and nothing else.
 *
 * Neither says that what it read is right. The check sequence at the end of
 * the octets does, and that is wifi_frame.h's.
 */

#define WIFI_RATE_HZ 20000000
#define WIFI_PSDU_MAX 4095
#define WIFI_CARRIERS 52

enum wifi_format {
    WIFI_FORMAT_AG,          /* OFDM, 6 to 54 Mb/s */
    WIFI_FORMAT_B,           /* 802.11b, 1 to 11 Mb/s */
    WIFI_FORMAT_N,
    WIFI_FORMAT_AC,
    WIFI_FORMAT_AX,
    WIFI_FORMAT_COUNT
};

static inline const char *wifi_format_name(enum wifi_format format) {
    static const char *const names[WIFI_FORMAT_COUNT] = { "a/g", "b", "n",
                                                          "ac", "ax" };

    return (unsigned)format < WIFI_FORMAT_COUNT ? names[format] : "unknown";
}

#define WIFI_TRACE_POINTS 960

/* What a frame looked like on the way, for charts. */
struct wifi_trace {
    float channel_db[WIFI_CARRIERS];   /* against its own mean, lowest first */
    int carriers;            /* 52, or 0 for a format that has none */
    float point_i[WIFI_TRACE_POINTS];  /* 1.0 is an average point */
    float point_q[WIFI_TRACE_POINTS];
    int points;
    int bits_per_point;      /* 1, 2, 4 or 6 */
};

enum wifi_phy_result {
    WIFI_PHY_NOTHING,        /* nothing known after what looked like a start */
    WIFI_PHY_MORE,           /* `need` samples are wanted to say */
    WIFI_PHY_BAD_SIGNAL,     /* a preamble, and no rate and length after it */
    WIFI_PHY_UNREAD,         /* a newer format, whose own check passed */
    WIFI_PHY_OCTETS          /* `octets`, to be checked by the caller */
};

struct wifi_phy_frame {
    size_t start;            /* of the preamble, in the samples given */
    size_t end;              /* the first sample after the frame */
    size_t need;
    enum wifi_format format;
    int rate_kbps;           /* 0 for a format not read */
    int length;              /* octets, or 0 when the format does not say */
    int width_mhz;           /* 20, or what a newer format says */
    double offset_hz;
    float power;             /* mean |sample|^2 of the preamble */
    float snr_db;            /* over the 20 MHz, from the preamble */
    uint8_t octets[WIFI_PSDU_MAX + 1];
    struct wifi_trace trace;
};

#endif
