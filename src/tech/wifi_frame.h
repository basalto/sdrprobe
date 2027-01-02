#ifndef WIFI_FRAME_H
#define WIFI_FRAME_H

#include <stddef.h>
#include <stdint.h>

/*
 * What a WiFi frame says, from its octets (802.11-2020 clause 9).
 *
 * A frame is read only when its check sequence passes. What is read is its
 * header, and the whole of the three kinds that are addressed to anybody: a
 * beacon, a probe response and a probe request. The contents of anything else
 * are never looked at, and wifi_frame_kept() says where to cut them off.
 *
 * Every length in here was sent by somebody else, so each is held against the
 * frame it is in.
 */

#define WIFI_ADDRESS_OCTETS 6
#define WIFI_NAME_MAX 32
#define WIFI_CHECK_OCTETS 4

enum wifi_kind {
    WIFI_KIND_BEACON,
    WIFI_KIND_PROBE_RESPONSE,
    WIFI_KIND_PROBE_REQUEST,
    WIFI_KIND_MANAGEMENT,    /* any other */
    WIFI_KIND_ACK,
    WIFI_KIND_CTS,
    WIFI_KIND_RTS,
    WIFI_KIND_CONTROL,       /* any other */
    WIFI_KIND_DATA,
    WIFI_KIND_COUNT
};

const char *wifi_kind_name(enum wifi_kind kind);

/* What guards a network, as its beacon says. */
enum wifi_security {
    WIFI_SECURITY_UNKNOWN,
    WIFI_SECURITY_OPEN,
    WIFI_SECURITY_OWE,       /* encrypted, with nothing to know */
    WIFI_SECURITY_WEP,
    WIFI_SECURITY_WPA,
    WIFI_SECURITY_WPA2,
    WIFI_SECURITY_WPA2_WPA3,
    WIFI_SECURITY_WPA3,
    WIFI_SECURITY_ENTERPRISE
};

const char *wifi_security_name(enum wifi_security security);

/* From a beacon or a probe response. */
struct wifi_network {
    uint8_t name[WIFI_NAME_MAX];     /* anything at all, and not a string */
    int name_length;
    int hidden;              /* it sends a name with nothing in it */
    int channel;             /* the one it names, or 0 */
    int width_mhz;           /* 20, 40, 80 or 160 */
    int interval;            /* between beacons, in units of 1.024 ms */
    char country[3];         /* two letters, or empty */
    enum wifi_security security;
    int stations;            /* it says it has, or -1 */
    int load_percent;        /* of its channel, as it sees it, or -1 */
    int slowest_kbps, fastest_kbps;  /* of the rates before 802.11n, or 0 */
};

struct wifi_frame {
    enum wifi_kind kind;
    int type, subtype;
    int duration_us;         /* the air it claims after itself, or -1 */
    int retry, protected_contents;
    int address_count;
    uint8_t address[4][WIFI_ADDRESS_OCTETS];
    /* Which of those is who, or -1 when the frame does not say. An
       acknowledgement names whom it is for and not who sends it. */
    int to, from, network;
    int sequence, fragment;  /* or -1 */
    int priority;            /* of the QoS field, or -1 */
    int header_length;
    int has_details;         /* `details` is filled in */
    struct wifi_network details;
    int asks_name;           /* a probe request for one network by name */
    uint8_t asked[WIFI_NAME_MAX];
    int asked_length;
};

/* The 32-bit check sequence of 9.2.4.8 over `length` octets. */
uint32_t wifi_check_sequence(const uint8_t *octets, size_t length);

/* Returns 0, or -1 when the check at the end of `length` octets does not pass,
   or passes on something too short to be what it says it is. */
int wifi_frame_read(const uint8_t *octets, int length, struct wifi_frame *out);

/* How many of the octets may be kept: all but the check of the three kinds
   above, and the header alone of anything else. */
int wifi_frame_kept(const struct wifi_frame *frame, int length);

/* A random address is made up by the device and does not last. */
static inline int wifi_address_random(const uint8_t *address) {
    return (address[0] & 3) == 2;
}
/* One that means several stations, and so nobody in particular. */
static inline int wifi_address_group(const uint8_t *address) {
    return address[0] & 1;
}

/* "aa:bb:cc:dd:ee:ff", which takes 18. */
void wifi_address_text(const uint8_t *address, char out[18]);

/*
 * A name as text: what is not printable UTF-8 is written \xNN, and so is a
 * backslash that would read as one of those. Always ended, and never cut
 * inside a character. WIFI_NAME_TEXT_MAX is room for any name.
 */
#define WIFI_NAME_TEXT_MAX (4 * WIFI_NAME_MAX + 1)
void wifi_name_text(const uint8_t *name, int length, char *out, size_t cap);

#endif
