#include "tech/wifi_pcap.h"

#include <math.h>
#include <string.h>

#include "tech/wifi_channel.h"

#define LINK_RADIOTAP 127

static uint8_t *put16(uint8_t *p, unsigned v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    return p + 2;
}

static uint8_t *put32(uint8_t *p, uint32_t v) {
    return put16(put16(p, v & 0xffff), v >> 16);
}

size_t wifi_pcap_begin(uint8_t out[WIFI_PCAP_FILE_OCTETS]) {
    uint8_t *p = put32(out, 0xa1b2c3d4);     /* microseconds */

    p = put16(p, 2);
    p = put16(p, 4);
    p = put32(p, 0);
    p = put32(p, 0);
    p = put32(p, WIFI_PCAP_RECORD_MAX);
    p = put32(p, LINK_RADIOTAP);
    return (size_t)(p - out);
}

size_t wifi_pcap_record(const struct wifi_log_entry *e, double wall,
                        uint8_t out[WIFI_PCAP_RECORD_MAX]) {
    double hz = wifi_channel_hz(e->channel);
    double level = e->level_dbfs - WIFI_PCAP_LEVEL_DBFS;
    uint64_t us = wall > 0.0 ? (uint64_t)llround(wall * 1e6) : 0;
    int whole = e->length - WIFI_CHECK_OCTETS;
    uint8_t *p = out;

    if (!e->believed || e->kept_length <= 0 || e->kept_length > WIFI_KEPT_MAX)
        return 0;
    if (whole < e->kept_length)
        whole = e->kept_length;
    p = put32(p, (uint32_t)(us / 1000000));
    p = put32(p, (uint32_t)(us % 1000000));
    p = put32(p, (uint32_t)(WIFI_PCAP_TAP_OCTETS + e->kept_length));
    p = put32(p, (uint32_t)(WIFI_PCAP_TAP_OCTETS + whole));

    /* Version, a spare octet, the length, and which fields there are: the
       time, the flags, the rate, the channel and the level. */
    p = put16(p, 0);
    p = put16(p, WIFI_PCAP_TAP_OCTETS);
    p = put32(p, 1u << 0 | 1u << 1 | 1u << 2 | 1u << 3 | 1u << 12);
    p = put32(p, (uint32_t)us);
    p = put32(p, (uint32_t)(us >> 32));
    *p++ = 0;                                /* and no check at the end */
    *p++ = (uint8_t)(e->rate_kbps / 500);
    p = put16(p, (unsigned)lround(hz / 1e6));
    p = put16(p, (e->format == WIFI_FORMAT_B ? 0x0020 : 0x0040) |
                     (hz < 3e9 ? 0x0080 : 0x0100));
    *p++ = (uint8_t)lround(fmin(fmax(level, 0.0), 255.0));
    memcpy(p, e->kept, (size_t)e->kept_length);
    return (size_t)(p - out) + (size_t)e->kept_length;
}
