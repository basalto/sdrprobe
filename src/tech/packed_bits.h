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

#endif
