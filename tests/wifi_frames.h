#ifndef WIFI_FRAMES_H
#define WIFI_FRAMES_H

#include <stdint.h>
#include <string.h>

/*
 * Invented WiFi frames for the checks: no address or name here was heard. The
 * access points are 02:00:00:00:01:xx and the devices 02:00:00:00:02:xx.
 */

struct wifi_octets {
    uint8_t at[2400];
    int length;
};

static inline void wifi_put(struct wifi_octets *f, const void *what, int size) {
    memcpy(f->at + f->length, what, (size_t)size);
    f->length += size;
}

static inline void wifi_put_address(struct wifi_octets *f, int group, int n) {
    uint8_t a[6] = { 2, 0, 0, 0, (uint8_t)group, (uint8_t)n };

    if (!group)
        memset(a, 0xff, 6);
    wifi_put(f, a, 6);
}

static inline void wifi_put_element(struct wifi_octets *f, int id,
                                    const void *what, int size) {
    uint8_t head[2] = { (uint8_t)id, (uint8_t)size };

    wifi_put(f, head, 2);
    wifi_put(f, what, size);
}

/* The check at the end, worked out a bit at a time. */
static inline void wifi_close(struct wifi_octets *f) {
    uint32_t reg = 0xffffffffu;
    int n, k;
    uint8_t tail[4];

    for (n = 0; n < f->length; n++)
        for (k = 0; k < 8; k++) {
            uint32_t back = (reg ^ (uint32_t)(f->at[n] >> k)) & 1;
            reg = reg >> 1 ^ (back ? 0xedb88320u : 0);
        }
    for (n = 0; n < 4; n++)
        tail[n] = (uint8_t)(~reg >> (8 * n));
    wifi_put(f, tail, 4);
}

/* A beacon (0x80) or probe response (0x50) up to its elements. */
static inline struct wifi_octets wifi_opening(int first, int ap, int sequence,
                                              int private) {
    struct wifi_octets f = { { 0 }, 0 };
    uint8_t head[4] = { (uint8_t)first, 0, 0, 0 };
    uint8_t order[2] = { (uint8_t)(sequence << 4), (uint8_t)(sequence >> 4) };
    uint8_t fixed[12] = { 1, 2, 3, 4, 5, 6, 7, 8, 100, 0, 0x01, 0x04 };

    fixed[10] |= (uint8_t)(private ? 0x10 : 0);
    wifi_put(&f, head, 4);
    wifi_put_address(&f, first == 0x80 ? 0 : 2, 1);
    wifi_put_address(&f, 1, ap);
    wifi_put_address(&f, 1, ap);
    wifi_put(&f, order, 2);
    wifi_put(&f, fixed, 12);
    return f;
}

static inline void wifi_put_rsn(struct wifi_octets *f, int management,
                                int another) {
    uint8_t rsn[24] = { 1, 0, 0, 0x0f, 0xac, 4, 1, 0, 0, 0x0f, 0xac, 4,
                        1, 0, 0, 0x0f, 0xac, (uint8_t)management,
                        0, 0x0f, 0xac, (uint8_t)another, 0, 0 };

    rsn[12] = another ? 2 : 1;
    if (another) {
        wifi_put_element(f, 48, rsn, 24);
    } else {
        rsn[18] = rsn[19] = 0;
        wifi_put_element(f, 48, rsn, 20);
    }
}

/* A whole beacon of a WPA2 network. */
static inline struct wifi_octets wifi_beacon(int ap, const char *name,
                                             int channel, int sequence) {
    struct wifi_octets f = wifi_opening(0x80, ap, sequence, 1);
    uint8_t rates[8] = { 0x82, 0x84, 0x8b, 0x96, 0x0c, 0x12, 0x18, 0x24 };
    uint8_t on = (uint8_t)channel;

    wifi_put_element(&f, 0, name, (int)strlen(name));
    wifi_put_element(&f, 1, rates, 8);
    wifi_put_element(&f, 3, &on, 1);
    wifi_put_rsn(&f, 2, 0);
    wifi_close(&f);
    return f;
}

/* A data frame from a device to its access point, with these contents. */
static inline struct wifi_octets wifi_data(int ap, int device, int sequence,
                                           const void *contents, int size) {
    struct wifi_octets f = { { 0 }, 0 };
    uint8_t head[4] = { 0x88, 0x41, 44, 0 };
    uint8_t tail[4] = { (uint8_t)(sequence << 4), (uint8_t)(sequence >> 4), 5,
                        0 };

    wifi_put(&f, head, 4);
    wifi_put_address(&f, 1, ap);
    wifi_put_address(&f, 2, device);
    wifi_put_address(&f, 3, 1);
    wifi_put(&f, tail, 4);
    wifi_put(&f, contents, size);
    wifi_close(&f);
    return f;
}

static inline struct wifi_octets wifi_asking(int device, const char *name,
                                             int sequence) {
    struct wifi_octets f = { { 0 }, 0 };
    uint8_t head[4] = { 0x40, 0, 0, 0 };
    uint8_t order[2] = { (uint8_t)(sequence << 4), (uint8_t)(sequence >> 4) };
    uint8_t rates[2] = { 0x02, 0x04 };

    wifi_put(&f, head, 4);
    wifi_put_address(&f, 0, 0);
    wifi_put_address(&f, 2, device);
    wifi_put_address(&f, 0, 0);
    wifi_put(&f, order, 2);
    wifi_put_element(&f, 0, name, (int)strlen(name));
    wifi_put_element(&f, 1, rates, 2);
    wifi_close(&f);
    return f;
}

static inline struct wifi_octets wifi_ack(int device) {
    struct wifi_octets f = { { 0 }, 0 };
    uint8_t head[4] = { 0xd4, 0, 0, 0 };

    wifi_put(&f, head, 4);
    wifi_put_address(&f, 2, device);
    wifi_close(&f);
    return f;
}

#endif
