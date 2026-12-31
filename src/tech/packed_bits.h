#ifndef PACKED_BITS_H
#define PACKED_BITS_H

#include <stdint.h>

/*
 * Reading ASN.1's unaligned packed encoding, which LTE's and 5G's messages
 * share: a field is the bits its range needs, wherever the last one ended.
 */

/* Bits still to come. Running out is remembered rather than tested at every
   read: a zero comes back and the message is refused at the end. */
struct packed_bits {
    const uint8_t *bits;
    int count, at, short_of;
};

/* Up to 64 of them, or more to pass over. */
static inline uint64_t packed_take(struct packed_bits *r, int count) {
    uint64_t value = 0;

    while (count--) {
        value <<= 1;
        if (r->at < r->count)
            value |= r->bits[r->at++] & 1u;
        else
            r->short_of = 1;
    }
    return value;
}

/* A digit is an integer from 0 to 9 in four bits, which can hold more. Returns
   0 when one does. */
static inline int packed_digits(struct packed_bits *r, int count, char *out) {
    int i, good = 1;

    for (i = 0; i < count; i++) {
        int digit = (int)packed_take(r, 4);

        if (digit > 9)
            good = 0;
        out[i] = (char)('0' + digit % 10);
    }
    out[count] = '\0';
    return good;
}

/* An operator's country and network code. A country left out is the one before
   it in the list, `last`, which is NULL for the first. */
static inline int packed_operator(struct packed_bits *r, const char *last,
                                  char mcc[4], char mnc[4]) {
    int i;

    if (packed_take(r, 1)) {
        if (!packed_digits(r, 3, mcc))
            return 0;
    } else if (last) {
        for (i = 0; i < 4; i++)
            mcc[i] = last[i];
    } else {
        return 0;
    }
    return packed_digits(r, packed_take(r, 1) ? 3 : 2, mnc);
}

/*
 * What carries its length in bytes ahead of it: `inside` reads it and `r` goes
 * past it. A length that does not fit is running out; one in pieces, which is
 * 16384 bytes or more, is too.
 */
static inline void packed_open(struct packed_bits *r,
                               struct packed_bits *inside) {
    int bytes = (int)packed_take(r, 8);

    if (bytes & 0x80)
        bytes = (bytes & 0x40) ? r->count : (bytes & 0x3f) << 8 |
                                                (int)packed_take(r, 8);
    inside->bits = r->bits + r->at;
    inside->at = 0;
    inside->short_of = 0;
    if (r->short_of || bytes > (r->count - r->at) / 8) {
        r->short_of = 1;
        inside->count = 0;
        return;
    }
    inside->count = 8 * bytes;
    r->at += 8 * bytes;
}

/*
 * What an extended sequence carries past the fields its first release had: a
 * count, a flag for each addition, and each with its length. Fills `wanted`
 * with addition number `index` and returns 1 when it is there. NULL passes over
 * all of them. More than 64 of them is running out.
 */
static inline int packed_additions(struct packed_bits *r, int index,
                                   struct packed_bits *wanted) {
    uint64_t present;
    int count, i, found = 0;

    if (packed_take(r, 1)) {
        r->short_of = 1;
        return 0;
    }
    count = (int)packed_take(r, 6) + 1;
    present = packed_take(r, count);
    for (i = 0; i < count && !r->short_of; i++) {
        struct packed_bits inside;

        if (!(present >> (count - 1 - i) & 1u))
            continue;
        packed_open(r, &inside);
        if (wanted && i == index) {
            *wanted = inside;
            found = 1;
        }
    }
    return found && !r->short_of;
}

#endif
