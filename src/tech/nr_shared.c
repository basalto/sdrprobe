#include "tech/nr_shared.h"

#include <math.h>
#include <string.h>

#include "tech/lte_gold.h"
#include "tech/nr_ldpc.h"

/* The address that system information is sent to. */
#define SYSTEM_INFORMATION 0xffffu
/* On a message this short. */
#define PARITY_BITS 16

/* 38.214 table 5.1.2.1.1-2: when the first reference symbol is the slot's
   third. When it is the fourth, one that begins at 2 begins at 3 and ends
   where it did. The rows left at nothing are the short ones. */
static const struct {
    uint8_t first, symbols;
} times[16] = {
    { 2, 12 }, { 2, 10 }, { 2, 9 }, { 2, 7 }, { 2, 5 }, { 0, 0 }, { 0, 0 },
    { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 1, 13 }, { 1, 6 }, { 2, 4 },
    { 0, 0 }, { 0, 0 }
};

/* 38.214 table 5.1.3.1-1 as far as two bits to a symbol goes: bits of message
   to 1024 sent. */
static const uint16_t rates[10] = {
    120, 157, 193, 251, 308, 379, 449, 526, 602, 679
};

/* 38.214 table 5.1.3.2-1, up to the longest system information may be. */
static const uint16_t sizes[] = {
    24, 32, 40, 48, 56, 64, 72, 80, 88, 96, 104, 112, 120, 128, 136, 144, 152,
    160, 168, 176, 184, 192, 208, 224, 240, 256, 272, 288, 304, 320, 336, 352,
    368, 384, 408, 432, 456, 480, 504, 528, 552, 576, 608, 640, 672, 704, 736,
    768, 808, 848, 888, 928, 984, 1032, 1064, 1128, 1160, 1192, 1224, 1256,
    1288, 1320, 1352, 1416, 1480, 1544, 1608, 1672, 1736, 1800, 1864, 1928,
    2024, 2088, 2152, 2216, 2280, 2408, 2472, 2536, 2600, 2664, 2728, 2792,
    2856, 2976
};

static int message_bits(int subcarriers, int rate) {
    double room = subcarriers * 2.0 * rate / 1024.0;
    int step = 8, wanted;
    size_t n;

    /* Down to a multiple of a power of two, about 64 of them to `room`. */
    while (step * 128 <= room)
        step *= 2;
    wanted = (int)(room / step) * step;
    for (n = 0; n < sizeof(sizes) / sizeof(sizes[0]); n++)
        if (sizes[n] >= wanted)
            return sizes[n];
    return 0;
}

int nr_shared_from(const struct nr_assignment *a, int first_dmrs_symbol,
                   struct nr_shared *out) {
    int end, subcarriers;

    if (a->interleaved || a->modulation_coding > 9 ||
        a->time_allocation < 0 || a->time_allocation > 15 ||
        !times[a->time_allocation].symbols)
        return -1;
    memset(out, 0, sizeof(*out));
    out->first_block = a->first_block;
    out->blocks = a->blocks;
    out->version = a->redundancy_version;
    out->first_symbol = times[a->time_allocation].first;
    end = out->first_symbol + times[a->time_allocation].symbols;
    /* The row of four symbols is the one that does not move with the
       reference signal, and cannot be used when that comes fourth. */
    if (first_dmrs_symbol == 3 && out->first_symbol == 2) {
        if (a->time_allocation == 13)
            return -1;
        out->first_symbol = 3;
    }
    out->symbols = end - out->first_symbol;
    /* The first, and up to two more by where the transmission ends: 38.211
       table 7.4.1.1.2-3. */
    out->dmrs[out->dmrs_count++] = first_dmrs_symbol;
    if (end >= 13) {
        out->dmrs[out->dmrs_count++] = 7;
        out->dmrs[out->dmrs_count++] = 11;
    } else if (end >= 10) {
        out->dmrs[out->dmrs_count++] = 6;
        out->dmrs[out->dmrs_count++] = 9;
    } else if (end >= 8) {
        out->dmrs[out->dmrs_count++] = 7;
    }
    subcarriers = out->blocks * NR_BLOCK_SUBCARRIERS *
                  (out->symbols - out->dmrs_count);
    out->soft_bits = 2 * subcarriers;
    out->bits = message_bits(subcarriers, rates[a->modulation_coding]);
    return out->bits ? 0 : -1;
}

void nr_shared_dmrs(const struct nr_shared *s, int pci, int slot, int symbol,
                    float *re, float *im) {
    uint8_t c[12 * NR_CONTROL_BLOCKS_MAX];
    /* 38.211 section 7.4.1.1.1, and counted from the first block of the
       control resource set, not of the transmission. */
    uint32_t seed = ((uint32_t)(NR_SLOT_SYMBOLS * slot + symbol + 1) *
                     (uint32_t)(2 * pci + 1) << 17) + 2u * (uint32_t)pci;
    int from = 6 * s->first_block, count = 6 * s->blocks, n;

    lte_gold_sequence(seed & 0x7fffffffu, 2 * (from + count), c);
    for (n = 0; n < count; n++) {
        re[n] = (1.0f - 2.0f * c[2 * (from + n)]) * (float)M_SQRT1_2;
        im[n] = (1.0f - 2.0f * c[2 * (from + n) + 1]) * (float)M_SQRT1_2;
    }
}

static uint32_t parity_of(const uint8_t *bits, int count) {
    uint32_t crc = 0;
    int i;

    for (i = 0; i < count; i++) {
        crc ^= (uint32_t)bits[i] << 15;
        crc = (crc << 1) ^ (crc & 0x8000u ? 0x11021u : 0u);
    }
    return crc & 0xffffu;
}

static uint32_t scrambling(int pci) {
    return (SYSTEM_INFORMATION << 15) + (uint32_t)pci;
}

void nr_shared_encode(const struct nr_shared *s, int pci,
                      const uint8_t *message, float *soft) {
    uint8_t block[NR_SHARED_BITS_MAX + PARITY_BITS];
    uint8_t sent[NR_SHARED_SOFT_MAX], c[NR_SHARED_SOFT_MAX];
    uint32_t parity = parity_of(message, s->bits);
    struct nr_ldpc code;
    int i;

    memcpy(block, message, (size_t)s->bits);
    for (i = 0; i < PARITY_BITS; i++)
        block[s->bits + i] = (uint8_t)((parity >> (PARITY_BITS - 1 - i)) & 1u);
    nr_ldpc_make(&code, s->bits + PARITY_BITS);
    nr_ldpc_encode(&code, block, s->version, sent, s->soft_bits);
    lte_gold_sequence(scrambling(pci), s->soft_bits, c);
    for (i = 0; i < s->soft_bits; i++)
        soft[i] = sent[i] ^ c[i] ? -1.0f : 1.0f;
}

int nr_shared_decode(const struct nr_shared *s, int pci, const float *soft,
                     uint8_t *message) {
    static _Thread_local float code[NR_LDPC_CODE_MAX];
    static _Thread_local float mine[NR_SHARED_SOFT_MAX];
    uint8_t block[NR_LDPC_BLOCK_MAX], c[NR_SHARED_SOFT_MAX];
    struct nr_ldpc ldpc;
    int i, any = 0;

    nr_ldpc_make(&ldpc, s->bits + PARITY_BITS);
    lte_gold_sequence(scrambling(pci), s->soft_bits, c);
    for (i = 0; i < s->soft_bits; i++)
        mine[i] = c[i] ? -soft[i] : soft[i];
    memset(code, 0, sizeof(code));
    nr_ldpc_add(&ldpc, mine, s->soft_bits, s->version, code);
    if (!nr_ldpc_decode(&ldpc, code, block) ||
        parity_of(block, s->bits + PARITY_BITS))
        return 0;
    /* Nothing but zeros has a good parity, and is what silence reads as. */
    for (i = 0; i < s->bits; i++)
        any |= block[i];
    if (any)
        memcpy(message, block, (size_t)s->bits);
    return any;
}
