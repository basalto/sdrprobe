#ifndef WIRE_BYTES_H
#define WIRE_BYTES_H

#include <stdint.h>
#include <string.h>

/* Little-endian, whatever this runs on: a browser's DataView reads it with
   `littleEndian: true`. Each returns where the next goes. */

static inline uint8_t *put_u16le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    return p + 2;
}

static inline uint8_t *put_u32le(uint8_t *p, uint32_t v) {
    int i;

    for (i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (8 * i));
    return p + 4;
}

static inline uint8_t *put_u64le(uint8_t *p, uint64_t v) {
    int i;

    for (i = 0; i < 8; i++)
        p[i] = (uint8_t)(v >> (8 * i));
    return p + 8;
}

static inline uint8_t *put_floats_le(uint8_t *p, const float *values,
                                     int count) {
    int i;

    for (i = 0; i < count; i++) {
        uint32_t bits;

        memcpy(&bits, &values[i], sizeof(bits));
        p = put_u32le(p, bits);
    }
    return p;
}

#endif
