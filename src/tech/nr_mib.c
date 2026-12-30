#include "tech/nr_mib.h"

#include <math.h>
#include <string.h>

#include "tech/lte_gold.h"

/*
 * Every table here was read out of three implementations that share no code --
 * srsRAN, OpenAirInterface and py3gpp -- and they agree. An encoder and a
 * decoder that share a wrong one agree as well, so what says these are right
 * is a cell on air whose parity passes (check-pipelines).
 */

#define CODE NR_MIB_CODE_BITS
#define STAGES 9
#define BLOCK NR_MIB_BLOCK_BITS
#define PAYLOAD NR_MIB_PAYLOAD_BITS

/* The 56 places of 512 that carry anything: the most reliable of 38.212's
   sequence, table 5.3.1.2-1, in order of place. */
static const uint16_t carrying[BLOCK] = {
    247, 253, 254, 255, 367, 375, 379, 381, 382, 383, 415, 431, 439, 441,
    443, 444, 445, 446, 447, 463, 469, 470, 471, 473, 474, 475, 476, 477,
    478, 479, 483, 485, 486, 487, 489, 490, 491, 492, 493, 494, 495, 497,
    498, 499, 500, 501, 502, 503, 504, 505, 506, 507, 508, 509, 510, 511
};

/* Which bit of the block goes in each: table 5.3.1.1-1 cut down to 56. */
static const uint8_t spread[BLOCK] = {
    0, 2, 3, 5, 7, 10, 11, 12, 14, 15, 18, 19, 21, 24, 26, 30, 31, 32, 1, 4,
    6, 8, 13, 16, 20, 22, 25, 27, 33, 9, 17, 23, 28, 34, 29, 35, 36, 37, 38,
    39, 40, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 54, 55
};

/* The order of the coded bits, in 32 runs of 16: table 5.4.1.1-1. */
static const uint8_t runs[32] = {
    0, 1, 2, 4, 3, 5, 6, 7, 8, 16, 9, 17, 10, 18, 11, 19,
    12, 20, 13, 21, 14, 22, 15, 23, 24, 25, 26, 28, 27, 29, 30, 31
};

/* Where each bit of the payload goes: table 7.1.1-1. The frame number takes
   the first ten, the half frame the next, then three for the block, and the
   rest of the message what is left. */
static const uint8_t place[PAYLOAD] = {
    16, 23, 18, 17, 8, 30, 10, 6, 24, 7, 0, 5, 3, 2, 1, 4,
    9, 11, 12, 13, 14, 15, 19, 20, 21, 22, 25, 26, 27, 28, 29, 31
};
#define PLACE_FRAME 0
#define PLACE_HALF 10
#define PLACE_BLOCK 11
#define PLACE_REST 14
/* The frame number's third and second bits from the bottom, which say which
   stretch of the scrambling sequence is in force and so are not scrambled. */
#define PLACE_THIRD 7
#define PLACE_SECOND 8

static uint32_t parity(const uint8_t *bits, int count) {
    uint32_t crc = 0;
    int i;

    for (i = 0; i < count; i++) {
        uint32_t top = ((crc >> 23) ^ bits[i]) & 1u;

        crc = (crc << 1) & 0xffffffu;
        if (top)
            crc ^= 0xb2b117u;
    }
    return crc;
}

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

static int coded_place(int i) {
    return runs[i / 16] * 16 + i % 16;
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
    put(rest, &at, 1, mib->first_pilot_symbol == 3);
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
    mib->subcarrier_offset = take(rest, &at, 4) + 16 * in[place[PLACE_BLOCK]];
    mib->first_pilot_symbol = take(rest, &at, 1) ? 3 : 2;
    mib->control_set = take(rest, &at, 4);
    mib->search_space = take(rest, &at, 4);
    mib->barred = !take(rest, &at, 1);
    mib->same_frequency_allowed = !take(rest, &at, 1);
    return 1;
}

int nr_mib_same_cell(const struct nr_mib *a, const struct nr_mib *b) {
    return a->subcarrier_offset == b->subcarrier_offset &&
           a->common_spacing_khz == b->common_spacing_khz &&
           a->first_pilot_symbol == b->first_pilot_symbol &&
           a->control_set == b->control_set &&
           a->search_space == b->search_space && a->barred == b->barred &&
           a->same_frequency_allowed == b->same_frequency_allowed;
}

void nr_mib_encode(const struct nr_mib *mib, int pci,
                   float soft[NR_MIB_SOFT_BITS]) {
    uint8_t block[BLOCK], code[CODE] = { 0 };
    uint32_t crc;
    int i, half;

    payload_pack(mib, block);
    scramble_payload(block, pci);
    crc = parity(block, PAYLOAD);
    for (i = 0; i < BLOCK - PAYLOAD; i++)
        block[PAYLOAD + i] = (uint8_t)((crc >> (23 - i)) & 1u);
    for (i = 0; i < BLOCK; i++)
        code[carrying[i]] = block[spread[i]];
    for (half = 1; half < CODE; half *= 2)
        for (i = 0; i < CODE; i++)
            if (!(i & half))
                code[i] ^= code[i + half];
    for (i = 0; i < NR_MIB_SOFT_BITS; i++)
        soft[i] = code[coded_place(i % CODE)] ? -1.0f : 1.0f;
    scramble_soft(soft, pci, mib->block_index);
}

/* ------------------------------------------------------------------ */
/* The polar code, by successive cancellation with a list.             */
/* ------------------------------------------------------------------ */

/*
 * The code is a tree: 512 values at the root, one bit at each leaf, and the
 * leaves decided left to right. A bit that carries nothing is known to be 0;
 * at one that carries something every survivor goes on both ways, and the
 * eight that have had to believe the fewest unlikely things are kept. The
 * parity picks among them at the end.
 *
 * Level l holds nodes of 512 >> l values, and only the node being worked on
 * is kept, so a survivor is one array of 511 values and one of 511 bits.
 */
#define SURVIVORS 8

struct survivor {
    float penalty;
    float value[CODE];         /* levels 1 to 9, each from CODE >> level on */
    uint8_t left[CODE];        /* a finished left node's bits, likewise */
    uint8_t bits[BLOCK];
};

static float value_to_leaf(struct survivor *s, const float *root, int leaf) {
    int level = STAGES, i;

    /* The nodes above this leaf that the last one was not under: a right one
       and then only left ones. */
    while (level > 1 && !((leaf >> (STAGES - level)) & 1))
        level--;
    for (; level <= STAGES; level++) {
        int half = CODE >> level;
        const float *above = level == 1 ? root : s->value + 2 * half;
        float *here = s->value + half;
        int right = (leaf >> (STAGES - level)) & 1;

        for (i = 0; i < half; i++) {
            float a = above[i], b = above[i + half];

            if (right) {
                here[i] = s->left[half + i] ? b - a : b + a;
            } else {
                float least = fminf(fabsf(a), fabsf(b));

                here[i] = (a < 0.0f) != (b < 0.0f) ? -least : least;
            }
        }
    }
    return s->value[1];
}

static void settle_leaf(struct survivor *s, int leaf, uint8_t bit) {
    uint8_t node[CODE];
    int size = 1, i;

    if (leaf == CODE - 1)
        return;                 /* the last: nothing is worked out from it */
    node[0] = bit;
    while (size < CODE / 2 && (leaf & size)) {
        for (i = 0; i < size; i++) {
            node[size + i] = node[i];
            node[i] ^= s->left[size + i];
        }
        size *= 2;
    }
    memcpy(s->left + size, node, (size_t)size);
}

static float cost(float value, int bit) {
    return (value < 0.0f) != bit ? fabsf(value) : 0.0f;
}

/* Returns 1 with the first block, likeliest first, whose parity passes. */
static int polar_decode(const float root[CODE], uint8_t block[BLOCK]) {
    static _Thread_local struct survivor pool[2][SURVIVORS];
    struct survivor *now = pool[0], *next = pool[1];
    int count = 1, carried = 0, leaf, i, k;

    memset(now, 0, sizeof(*now));
    for (leaf = 0; leaf < CODE; leaf++) {
        float value[SURVIVORS], cut[2 * SURVIVORS];
        int kept = 0;

        for (k = 0; k < count; k++)
            value[k] = value_to_leaf(&now[k], root, leaf);
        if (carried == BLOCK || leaf != carrying[carried]) {
            for (k = 0; k < count; k++) {
                now[k].penalty += cost(value[k], 0);
                settle_leaf(&now[k], leaf, 0);
            }
            continue;
        }
        for (k = 0; k < 2 * count; k++)
            cut[k] = now[k / 2].penalty + cost(value[k / 2], k & 1);
        for (k = 0; k < 2 * count; k++) {
            int better = 0;

            for (i = 0; i < 2 * count; i++)
                better += cut[i] < cut[k] || (cut[i] == cut[k] && i < k);
            if (better >= SURVIVORS)
                continue;
            next[kept] = now[k / 2];
            next[kept].penalty = cut[k];
            next[kept].bits[spread[carried]] = (uint8_t)(k & 1);
            settle_leaf(&next[kept++], leaf, (uint8_t)(k & 1));
        }
        carried++;
        count = kept;
        now = next;
        next = now == pool[0] ? pool[1] : pool[0];
    }
    for (;;) {
        int best = -1;

        for (k = 0; k < count; k++)
            if (now[k].penalty >= 0.0f &&
                (best < 0 || now[k].penalty < now[best].penalty))
                best = k;
        if (best < 0)
            return 0;
        if (parity(now[best].bits, BLOCK) == 0) {
            memcpy(block, now[best].bits, BLOCK);
            return 1;
        }
        now[best].penalty = -1.0f;
    }
}

int nr_mib_decode(const float soft[NR_MIB_SOFT_BITS], int pci, int block_index,
                  struct nr_mib *mib) {
    float mine[NR_MIB_SOFT_BITS], root[CODE] = { 0 };
    uint8_t block[BLOCK];
    struct nr_mib read = { 0 };
    int i, any = 0;

    if (pci < 0 || pci > 1007 || block_index < 0 || block_index > 7)
        return 0;
    memcpy(mine, soft, sizeof(mine));
    scramble_soft(mine, pci, block_index);
    for (i = 0; i < NR_MIB_SOFT_BITS; i++)
        root[coded_place(i % CODE)] += mine[i];
    if (!polar_decode(root, block))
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
