#ifndef LTE_CONVOLUTIONAL_H
#define LTE_CONVOLUTIONAL_H

#include <stdint.h>

/*
 * What the broadcast channel and the control channel's messages share: LTE's
 * tail-biting convolutional code, its interleaver's columns and the 16-bit
 * parity in front of both (36.212 sections 5.1.1, 5.1.3.1 and 5.1.4.2).
 *
 * A header for the reason lte_gold.h is one: neither side should depend on the
 * other, and two copies could disagree about what the standard fixes. The
 * decoders are not here. The broadcast channel can afford every closed path
 * and the control channel cannot.
 */

#define LTE_CONVOLUTIONAL_STATES 64
#define LTE_CONVOLUTIONAL_COLUMNS 32

/* Table 5.1.4-2: the order the interleaver's columns are read in. */
static inline int lte_convolutional_column(int index) {
    static const int order[LTE_CONVOLUTIONAL_COLUMNS] = {
        1, 17, 9, 25, 5, 21, 13, 29, 3, 19, 11, 27, 7, 23, 15, 31,
        0, 16, 8, 24, 4, 20, 12, 28, 2, 18, 10, 26, 6, 22, 14, 30
    };
    return order[index];
}

/*
 * One step of the encoder; returns the state after it. The register holds the
 * six previous bits, the most recent lowest, and the three generators are 133,
 * 171 and 165 octal, read as taps on the input and those six.
 */
static inline int lte_convolutional_step(int state, int input, int output[3]) {
    int s1 = state & 1, s2 = (state >> 1) & 1, s3 = (state >> 2) & 1;
    int s4 = (state >> 3) & 1, s5 = (state >> 4) & 1, s6 = (state >> 5) & 1;

    output[0] = input ^ s2 ^ s3 ^ s5 ^ s6;
    output[1] = input ^ s1 ^ s2 ^ s3 ^ s6;
    output[2] = input ^ s1 ^ s2 ^ s4 ^ s6;
    return ((state << 1) | input) & (LTE_CONVOLUTIONAL_STATES - 1);
}

/* g(D) = D^16 + D^12 + D^5 + 1, most significant bit first. */
static inline unsigned int lte_crc16(const uint8_t *bits, int count) {
    unsigned int reg = 0;
    int i;

    for (i = 0; i < count; i++) {
        unsigned int feedback = ((reg >> 15) ^ bits[i]) & 1u;
        reg = (reg << 1) & 0xffffu;
        if (feedback)
            reg ^= 0x1021u;
    }
    return reg;
}

#endif
