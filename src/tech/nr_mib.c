#include "tech/nr_mib.h"

#include <string.h>

#include "tech/lte_gold.h"
#include "tech/nr_polar.h"

/*
 * The table below was read out of three implementations that share no
 * code -- srsRAN, OpenAirInterface and py3gpp -- and they agree. What says it
 * is right is on air, in make probe-nr: a frame number two higher every 20 ms.
 */

#define BLOCK NR_MIB_BLOCK_BITS
#define PAYLOAD NR_MIB_PAYLOAD_BITS

/* Where each bit of the payload goes: table 7.1.1-1. The frame number takes
   the first ten, the half frame the next, then three that below 6 GHz are
   the offset's top bit and two spare, and the rest of the message what is
   left. */
static const uint8_t place[PAYLOAD] = {
    16, 23, 18, 17, 8, 30, 10, 6, 24, 7, 0, 5, 3, 2, 1, 4,
    9, 11, 12, 13, 14, 15, 19, 20, 21, 22, 25, 26, 27, 28, 29, 31
};
#define PLACE_FRAME 0
#define PLACE_HALF 10
#define PLACE_OFFSET_TOP 11
#define PLACE_REST 14
/* The frame number's third and second bits from the bottom, which say which
   stretch of the scrambling sequence is in force and so are not scrambled. */
#define PLACE_THIRD 7
#define PLACE_SECOND 8

/* The payload's own scrambling. Its own inverse. */
static void scramble_payload(uint8_t bits[PAYLOAD], int pci) {
    uint8_t c[4 * PAYLOAD];
    int stretch = 2 * bits[place[PLACE_THIRD]] + bits[place[PLACE_SECOND]];
    int next = stretch * (PAYLOAD - 3), i;

    lte_gold_sequence((uint32_t)pci, (int)sizeof(c), c);
    for (i = 0; i < PAYLOAD; i++)
        if (i != place[PLACE_HALF] && i != place[PLACE_THIRD] &&
            i != place[PLACE_SECOND])
            bits[i] ^= c[next++];
}

static void scramble_soft(float soft[NR_MIB_SOFT_BITS], int pci,
                          int block_index) {
    uint8_t c[8 * NR_MIB_SOFT_BITS];
    int i;

    lte_gold_sequence((uint32_t)pci, (block_index + 1) * NR_MIB_SOFT_BITS, c);
    for (i = 0; i < NR_MIB_SOFT_BITS; i++)
        if (c[block_index * NR_MIB_SOFT_BITS + i])
            soft[i] = -soft[i];
}

/* ------------------------------------------------------------------ */
/* The message. 38.331, with a bit ahead of it that says it is one.    */
/* ------------------------------------------------------------------ */

static void put(uint8_t *bits, int *at, int count, int value) {
    while (count--)
        bits[(*at)++] = (uint8_t)((value >> count) & 1);
}

static int take(const uint8_t *bits, int *at, int count) {
    int value = 0;

    while (count--)
        value = 2 * value + bits[(*at)++];
    return value;
}

static void payload_pack(const struct nr_mib *mib, uint8_t out[PAYLOAD]) {
    uint8_t rest[18], frame[10], when[4] = { 0 };
    int at = 0, i;

    put(frame, &at, 10, mib->frame_number);
    at = 0;
    put(rest, &at, 1, 0);
    put(rest, &at, 1, mib->common_spacing_khz == 30);
    put(rest, &at, 4, mib->subcarrier_offset & 15);
    put(rest, &at, 1, mib->first_dmrs_symbol == 3);
    put(rest, &at, 4, mib->control_set);
    put(rest, &at, 4, mib->search_space);
    put(rest, &at, 1, !mib->barred);
    put(rest, &at, 1, !mib->same_frequency_allowed);
    put(rest, &at, 1, 0);
    when[0] = (uint8_t)(mib->second_half != 0);
    when[1] = (uint8_t)(mib->subcarrier_offset >> 4);
    for (i = 0; i < 10; i++)
        out[place[PLACE_FRAME + i]] = frame[i];
    for (i = 0; i < 4; i++)
        out[place[PLACE_HALF + i]] = when[i];
    for (i = 0; i < 18; i++)
        out[place[PLACE_REST + i]] = rest[i];
}

/* Returns 0 for a payload that is some other kind of message. */
static int payload_unpack(const uint8_t in[PAYLOAD], struct nr_mib *mib) {
    uint8_t rest[18], frame[10];
    int at = 0, i;

    for (i = 0; i < 10; i++)
        frame[i] = in[place[PLACE_FRAME + i]];
    for (i = 0; i < 18; i++)
        rest[i] = in[place[PLACE_REST + i]];
    mib->frame_number = take(frame, &at, 10);
    mib->second_half = in[place[PLACE_HALF]];
    at = 0;
    if (take(rest, &at, 1))
        return 0;
    mib->common_spacing_khz = take(rest, &at, 1) ? 30 : 15;
    mib->subcarrier_offset = take(rest, &at, 4) +
                             16 * in[place[PLACE_OFFSET_TOP]];
    mib->first_dmrs_symbol = take(rest, &at, 1) ? 3 : 2;
    mib->control_set = take(rest, &at, 4);
    mib->search_space = take(rest, &at, 4);
    mib->barred = !take(rest, &at, 1);
    mib->same_frequency_allowed = !take(rest, &at, 1);
    return 1;
}

void nr_mib_encode(const struct nr_mib *mib, int pci,
                   float soft[NR_MIB_SOFT_BITS]) {
    uint8_t block[BLOCK], sent[NR_MIB_SOFT_BITS];
    struct nr_polar polar;
    uint32_t crc;
    int i;

    payload_pack(mib, block);
    scramble_payload(block, pci);
    crc = nr_parity(block, PAYLOAD, 0);
    for (i = 0; i < NR_PARITY_BITS; i++)
        block[PAYLOAD + i] = (uint8_t)((crc >> (23 - i)) & 1u);
    nr_polar_make(&polar, BLOCK, NR_MIB_SOFT_BITS);
    nr_polar_encode(&polar, block, sent);
    for (i = 0; i < NR_MIB_SOFT_BITS; i++)
        soft[i] = sent[i] ? -1.0f : 1.0f;
    scramble_soft(soft, pci, mib->block_index);
}

int nr_mib_decode(const float soft[NR_MIB_SOFT_BITS], int pci, int block_index,
                  struct nr_mib *mib) {
    float mine[NR_MIB_SOFT_BITS];
    struct nr_polar polar;
    uint8_t block[BLOCK];
    struct nr_mib read = { 0 };
    int i, any = 0;

    if (pci < 0 || pci > 1007 || block_index < 0 || block_index > 7)
        return 0;
    memcpy(mine, soft, sizeof(mine));
    scramble_soft(mine, pci, block_index);
    nr_polar_make(&polar, BLOCK, NR_MIB_SOFT_BITS);
    if (!nr_polar_decode(&polar, mine, 0, 0, block))
        return 0;
    /* All zeros has a parity of zero, and is what silence decodes to. */
    for (i = 0; i < PAYLOAD; i++)
        any |= block[i];
    if (!any)
        return 0;
    scramble_payload(block, pci);
    if (!payload_unpack(block, &read))
        return 0;
    read.block_index = block_index;
    *mib = read;
    return 1;
}
