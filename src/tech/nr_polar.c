#include "tech/nr_polar.h"

#include <math.h>
#include <string.h>

#define CODE NR_POLAR_CODE_BITS
#define STAGES 9

/*
 * The three tables are 38.212's, read out of srsRAN and OpenAirInterface,
 * which share no code and agree. An encoder and a decoder that share a wrong
 * one agree as well, so what says they are right is a cell on air whose parity
 * passes (check-pipelines, check-nr-sib1).
 */

/* The places of the code, the least reliable first: table 5.3.1.2-1. */
static const uint16_t reliability[CODE] = {
    0, 1, 2, 4, 8, 16, 32, 3, 5, 64, 9, 6, 17, 10, 18, 128, 12, 33, 65, 20,
    256, 34, 24, 36, 7, 129, 66, 11, 40, 68, 130, 19, 13, 48, 14, 72, 257, 21,
    132, 35, 258, 26, 80, 37, 25, 22, 136, 260, 264, 38, 96, 67, 41, 144, 28,
    69, 42, 49, 74, 272, 160, 288, 192, 70, 44, 131, 81, 50, 73, 15, 320, 133,
    52, 23, 134, 384, 76, 137, 82, 56, 27, 97, 39, 259, 84, 138, 145, 261, 29,
    43, 98, 88, 140, 30, 146, 71, 262, 265, 161, 45, 100, 51, 148, 46, 75,
    266, 273, 104, 162, 53, 193, 152, 77, 164, 268, 274, 54, 83, 57, 112, 135,
    78, 289, 194, 85, 276, 58, 168, 139, 99, 86, 60, 280, 89, 290, 196, 141,
    101, 147, 176, 142, 321, 31, 200, 90, 292, 322, 263, 149, 102, 105, 304,
    296, 163, 92, 47, 267, 385, 324, 208, 386, 150, 153, 165, 106, 55, 328,
    113, 154, 79, 269, 108, 224, 166, 195, 270, 275, 291, 59, 169, 114, 277,
    156, 87, 197, 116, 170, 61, 281, 278, 177, 293, 388, 91, 198, 172, 120,
    201, 336, 62, 282, 143, 103, 178, 294, 93, 202, 323, 392, 297, 107, 180,
    151, 209, 284, 94, 204, 298, 400, 352, 325, 155, 210, 305, 300, 109, 184,
    115, 167, 225, 326, 306, 157, 329, 110, 117, 212, 171, 330, 226, 387, 308,
    216, 416, 271, 279, 158, 337, 118, 332, 389, 173, 121, 199, 179, 228, 338,
    312, 390, 174, 393, 283, 122, 448, 353, 203, 63, 340, 394, 181, 295, 285,
    232, 124, 205, 182, 286, 299, 354, 211, 401, 185, 396, 344, 240, 206, 95,
    327, 402, 356, 307, 301, 417, 213, 186, 404, 227, 418, 302, 360, 111, 331,
    214, 309, 188, 449, 217, 408, 229, 159, 420, 310, 333, 119, 339, 218, 368,
    230, 391, 313, 450, 334, 233, 175, 123, 341, 220, 314, 424, 395, 355, 287,
    183, 234, 125, 342, 316, 241, 345, 452, 397, 403, 207, 432, 357, 187, 236,
    126, 242, 398, 346, 456, 358, 405, 303, 244, 189, 361, 215, 348, 419, 406,
    464, 362, 409, 219, 311, 421, 410, 231, 248, 369, 190, 364, 335, 480, 315,
    221, 370, 422, 425, 451, 235, 412, 343, 372, 317, 222, 426, 453, 237, 433,
    347, 243, 454, 318, 376, 428, 238, 359, 457, 399, 434, 349, 245, 458, 363,
    127, 191, 407, 436, 465, 246, 350, 460, 249, 411, 365, 440, 374, 423, 466,
    250, 371, 481, 413, 366, 468, 429, 252, 373, 482, 427, 414, 223, 472, 455,
    377, 435, 319, 484, 430, 488, 239, 378, 459, 437, 380, 461, 496, 351, 467,
    438, 251, 462, 442, 441, 469, 247, 367, 253, 375, 444, 470, 483, 415, 485,
    473, 474, 254, 379, 431, 489, 486, 476, 439, 490, 463, 381, 497, 492, 443,
    382, 498, 445, 471, 500, 446, 475, 487, 504, 255, 477, 491, 478, 383, 493,
    499, 502, 494, 501, 447, 505, 506, 479, 508, 495, 503, 507, 509, 510, 511
};

/* The order a block's bits go in, for the longest block: table 5.3.1.1-1. A
   shorter one keeps the ones that are left counting back from the end. */
static const uint8_t order[NR_POLAR_BLOCK_MAX] = {
    0, 2, 4, 7, 9, 14, 19, 20, 24, 25, 26, 28, 31, 34, 42, 45, 49, 50, 51, 53,
    54, 56, 58, 59, 61, 62, 65, 66, 67, 69, 70, 71, 72, 76, 77, 81, 82, 83,
    87, 88, 89, 91, 93, 95, 98, 101, 104, 106, 108, 110, 111, 113, 115, 118,
    119, 120, 122, 123, 126, 127, 129, 132, 134, 138, 139, 140, 1, 3, 5, 8,
    10, 15, 21, 27, 29, 32, 35, 43, 46, 52, 55, 57, 60, 63, 68, 73, 78, 84,
    90, 92, 94, 96, 99, 102, 105, 107, 109, 112, 114, 116, 121, 124, 128, 130,
    133, 135, 141, 6, 11, 16, 22, 30, 33, 36, 44, 47, 64, 74, 79, 85, 97, 100,
    103, 117, 125, 131, 136, 142, 12, 17, 23, 37, 48, 75, 80, 86, 137, 143,
    13, 18, 38, 144, 39, 145, 40, 146, 41, 147, 148, 149, 150, 151, 152, 153,
    154, 155, 156, 157, 158, 159, 160, 161, 162, 163
};

/* The order of the coded bits, in 32 runs of 16: table 5.4.1.1-1. */
static const uint8_t runs[32] = {
    0, 1, 2, 4, 3, 5, 6, 7, 8, 16, 9, 17, 10, 18, 11, 19,
    12, 20, 13, 21, 14, 22, 15, 23, 24, 25, 26, 28, 27, 29, 30, 31
};

static int coded_place(int i) {
    return runs[i / 16] * 16 + i % 16;
}

uint32_t nr_parity(const uint8_t *bits, int count, uint32_t crc) {
    int i;

    for (i = 0; i < count; i++) {
        uint32_t top = ((crc >> 23) ^ bits[i]) & 1u;

        crc = (crc << 1) & 0xffffffu;
        if (top)
            crc ^= 0xb2b117u;
    }
    return crc;
}

int nr_polar_make(struct nr_polar *p, int block_bits, int sent_bits) {
    uint8_t carries[CODE] = { 0 }, unsent[CODE] = { 0 };
    int missing = CODE - sent_bits, weak = 0, i, n;

    /* Sent in less than 289 bits the code would be a 256-bit one, and a block
       shorter than 36 is not always worth 512. */
    if (block_bits < 36 || block_bits > NR_POLAR_BLOCK_MAX || sent_bits < 289 ||
        (missing > 0 && 16 * block_bits > 7 * sent_bits))
        return -1;
    p->block_bits = block_bits;
    p->sent_bits = sent_bits;
    if (missing > 0) {
        /* The first of the coded bits are not sent, and so many of the first
           places are worth nothing that they carry nothing. */
        for (i = 0; i < missing; i++)
            unsent[coded_place(i)] = 1;
        weak = sent_bits >= 3 * CODE / 4
                   ? (3 * CODE - 2 * sent_bits + 3) / 4
                   : (9 * CODE - 4 * sent_bits + 15) / 16;
    }
    for (i = CODE - 1, n = 0; i >= 0 && n < block_bits; i--)
        if (reliability[i] >= weak && !unsent[reliability[i]]) {
            carries[reliability[i]] = 1;
            n++;
        }
    if (n < block_bits)
        return -1;
    for (i = 0, n = 0; i < CODE; i++)
        if (carries[i])
            p->carrying[n++] = (uint16_t)i;
    for (i = 0, n = 0; i < NR_POLAR_BLOCK_MAX; i++)
        if (order[i] >= NR_POLAR_BLOCK_MAX - block_bits)
            p->spread[n++] = (uint8_t)(order[i] - NR_POLAR_BLOCK_MAX +
                                       block_bits);
    return 0;
}

/* Which coded bit the `i`th sent one is. */
static int sent_place(const struct nr_polar *p, int i) {
    int missing = CODE - p->sent_bits;

    return coded_place(missing > 0 ? missing + i : i % CODE);
}

void nr_polar_encode(const struct nr_polar *p, const uint8_t *block,
                     uint8_t *sent) {
    uint8_t code[CODE] = { 0 };
    int i, half;

    for (i = 0; i < p->block_bits; i++)
        code[p->carrying[i]] = block[p->spread[i]];
    for (half = 1; half < CODE; half *= 2)
        for (i = 0; i < CODE; i++)
            if (!(i & half))
                code[i] ^= code[i + half];
    for (i = 0; i < p->sent_bits; i++)
        sent[i] = code[sent_place(p, i)];
}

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
    uint8_t bits[NR_POLAR_BLOCK_MAX];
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
static int decode(const struct nr_polar *p, const float root[CODE],
                  uint32_t start, uint16_t mask, uint8_t *block) {
    static _Thread_local struct survivor pool[2][SURVIVORS];
    struct survivor *now = pool[0], *next = pool[1];
    int count = 1, carried = 0, leaf, i, k;

    memset(now, 0, sizeof(*now));
    for (leaf = 0; leaf < CODE; leaf++) {
        float value[SURVIVORS], cut[2 * SURVIVORS];
        int kept = 0;

        for (k = 0; k < count; k++)
            value[k] = value_to_leaf(&now[k], root, leaf);
        if (carried == p->block_bits || leaf != p->carrying[carried]) {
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
            next[kept].bits[p->spread[carried]] = (uint8_t)(k & 1);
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
        for (i = 0; i < 16; i++)
            now[best].bits[p->block_bits - 16 + i] ^=
                (uint8_t)((mask >> (15 - i)) & 1);
        if (nr_parity(now[best].bits, p->block_bits, start) == 0) {
            memcpy(block, now[best].bits, (size_t)p->block_bits);
            return 1;
        }
        now[best].penalty = -1.0f;
    }
}

int nr_polar_decode(const struct nr_polar *p, const float *soft,
                    uint32_t start, uint16_t mask, uint8_t *block) {
    float root[CODE] = { 0 };
    int i;

    for (i = 0; i < p->sent_bits; i++)
        root[sent_place(p, i)] += soft[i];
    return decode(p, root, start, mask, block);
}
