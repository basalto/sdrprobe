#include "tech/nr_control.h"

#include <math.h>
#include <string.h>

#include "tech/lte_gold.h"
#include "tech/nr_polar.h"

/* The address that system information is sent to. */
#define SYSTEM_INFORMATION 0xffff
#define ASSIGNMENT_BITS_MAX 41

int nr_control_set_from(int spacing_khz, int control_set,
                        struct nr_control_set *out) {
    /* 38.213 table 13-1. */
    static const struct nr_control_set at_15[15] = {
        { 24, 2, 0, 15 }, { 24, 2, 2, 15 }, { 24, 2, 4, 15 },
        { 24, 3, 0, 15 }, { 24, 3, 2, 15 }, { 24, 3, 4, 15 },
        { 48, 1, 12, 15 }, { 48, 1, 16, 15 }, { 48, 2, 12, 15 },
        { 48, 2, 16, 15 }, { 48, 3, 12, 15 }, { 48, 3, 16, 15 },
        { 96, 1, 38, 15 }, { 96, 2, 38, 15 }, { 96, 3, 38, 15 }
    };
    /* And table 13-4. */
    static const struct nr_control_set at_30[16] = {
        { 24, 2, 0, 30 }, { 24, 2, 1, 30 }, { 24, 2, 2, 30 },
        { 24, 2, 3, 30 }, { 24, 2, 4, 30 }, { 24, 3, 0, 30 },
        { 24, 3, 1, 30 }, { 24, 3, 2, 30 }, { 24, 3, 3, 30 },
        { 24, 3, 4, 30 }, { 48, 1, 12, 30 }, { 48, 1, 14, 30 },
        { 48, 1, 16, 30 }, { 48, 2, 12, 30 }, { 48, 2, 14, 30 },
        { 48, 2, 16, 30 }
    };

    if ((spacing_khz != 15 && spacing_khz != 30) || control_set < 0 ||
        control_set >= (spacing_khz == 15 ? 15 : 16))
        return -1;
    *out = spacing_khz == 15 ? at_15[control_set] : at_30[control_set];
    return 0;
}

int nr_control_time_from(int search_space, int block_index,
                         const struct nr_control_set *set,
                         struct nr_control_time *out) {
    /* 38.213 table 13-11: milliseconds to the first, half slots from one
       block's to the next's, and the first symbol. Where blocks share a slot
       the second of them begins after the first's symbols. */
    static const struct {
        uint8_t after_ms, half_slots, symbol;
    } times[16] = {
        { 0, 2, 0 }, { 0, 1, 0 }, { 2, 2, 0 }, { 2, 1, 0 },
        { 5, 2, 0 }, { 5, 1, 0 }, { 7, 2, 0 }, { 7, 1, 0 },
        { 0, 4, 0 }, { 5, 4, 0 }, { 0, 2, 1 }, { 0, 2, 2 },
        { 2, 2, 1 }, { 2, 2, 2 }, { 5, 2, 1 }, { 5, 2, 2 }
    };
    int slots = nr_frame_slots(set->spacing_khz), slot;

    if (search_space < 0 || search_space > 15 || block_index < 0 ||
        block_index > 7)
        return -1;
    slot = slots / 10 * times[search_space].after_ms +
           block_index * times[search_space].half_slots / 2;
    out->slot = slot % slots;
    out->odd_frame = slot / slots % 2;
    out->symbol = times[search_space].symbol;
    if (times[search_space].half_slots == 1 && block_index % 2)
        out->symbol = set->symbols;
    return 0;
}

static int elements_of(const struct nr_control_set *set) {
    return set->blocks * set->symbols / NR_ELEMENT_BLOCKS;
}

int nr_control_candidates(const struct nr_control_set *set,
                          struct nr_control_candidate *out) {
    int total = elements_of(set), elements, count = 0;

    /* One of 16, two of 8, four of 4: 38.213 table 10.1-1. In a small set
       some of them are the same place. */
    for (elements = 16; elements >= 4; elements /= 2) {
        int tries = 16 / elements, k;

        for (k = 0; k < tries && total >= elements; k++) {
            int first = elements * (k * total / (elements * tries) %
                                    (total / elements));

            if (k && out[count - 1].first == first)
                continue;
            out[count].elements = elements;
            out[count++].first = first;
        }
    }
    return count;
}

void nr_control_blocks(const struct nr_control_set *set, int pci,
                       const struct nr_control_candidate *candidate,
                       uint8_t in_use[NR_CONTROL_BLOCKS_MAX]) {
    int total = elements_of(set), wide = NR_ELEMENT_BLOCKS / set->symbols, k, n;

    /* Written by rows of two and read by columns, and turned round by the
       cell's identity: 38.211 section 7.3.2.2. */
    memset(in_use, 0, NR_CONTROL_BLOCKS_MAX);
    for (k = candidate->first; k < candidate->first + candidate->elements;
         k++) {
        int bundle = (k % 2 * (total / 2) + k / 2 + pci) % total;

        for (n = 0; n < wide; n++)
            in_use[bundle * wide + n] = 1;
    }
}

void nr_control_dmrs(const struct nr_control_set *set, int pci, int slot,
                     int symbol, float *re, float *im) {
    uint8_t c[6 * NR_CONTROL_BLOCKS_MAX];
    /* 38.211 section 7.4.1.3.1. The top bits go: it is a 31-bit register. */
    uint32_t seed = ((uint32_t)(NR_SLOT_SYMBOLS * slot + symbol + 1) *
                     (uint32_t)(2 * pci + 1) << 17) + 2u * (uint32_t)pci;
    int n;

    lte_gold_sequence(seed & 0x7fffffffu, 6 * set->blocks, c);
    for (n = 0; n < 3 * set->blocks; n++) {
        re[n] = (1.0f - 2.0f * c[2 * n]) * (float)M_SQRT1_2;
        im[n] = (1.0f - 2.0f * c[2 * n + 1]) * (float)M_SQRT1_2;
    }
}

/* ------------------------------------------------------------------ */
/* The message: 38.212 section 7.3.1.2.1, for system information.      */
/* ------------------------------------------------------------------ */

/* Bits that a run of blocks within `blocks` takes. */
static int allocation_bits(int blocks) {
    int runs = blocks * (blocks + 1) / 2, bits = 0;

    while ((1 << bits) < runs)
        bits++;
    return bits;
}

static int allocation_of(const struct nr_assignment *g, int blocks) {
    if (g->blocks - 1 <= blocks / 2)
        return blocks * (g->blocks - 1) + g->first_block;
    return blocks * (blocks - g->blocks + 1) + blocks - 1 - g->first_block;
}

static int allocation_read(int value, int blocks, struct nr_assignment *g) {
    int count = value / blocks + 1, first = value % blocks;

    if (count + first > blocks) {
        count = blocks - count + 2;
        first = blocks - 1 - first;
    }
    g->blocks = count;
    g->first_block = first;
    /* A number past the last one that means something, or not the one the
       standard gives this run. */
    return count >= 1 && first >= 0 && count + first <= blocks &&
           allocation_of(g, blocks) == value;
}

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

/* The parity counts 24 ones that are not sent ahead of the message. */
static uint32_t parity_of_ones(void) {
    uint8_t ones[NR_PARITY_BITS];

    memset(ones, 1, sizeof(ones));
    return nr_parity(ones, NR_PARITY_BITS, 0);
}

static int assignment_code(const struct nr_control_set *set,
                      const struct nr_control_candidate *candidate,
                      struct nr_polar *polar) {
    int bits = allocation_bits(set->blocks) + 28;

    return nr_polar_make(polar, bits + NR_PARITY_BITS,
                         candidate->elements * NR_ELEMENT_BITS) < 0 ? 0 : bits;
}

void nr_assignment_encode(const struct nr_assignment *g,
                          const struct nr_control_set *set, int pci,
                          const struct nr_control_candidate *candidate,
                          float *soft) {
    uint8_t block[ASSIGNMENT_BITS_MAX + NR_PARITY_BITS];
    uint8_t sent[NR_CONTROL_SOFT_MAX], c[NR_CONTROL_SOFT_MAX];
    struct nr_polar polar;
    int at = 0, bits = assignment_code(set, candidate, &polar), i;
    uint32_t parity;

    put(block, &at, allocation_bits(set->blocks),
        allocation_of(g, set->blocks));
    put(block, &at, 4, g->time_allocation);
    put(block, &at, 1, g->interleaved);
    put(block, &at, 5, g->modulation_coding);
    put(block, &at, 2, g->redundancy_version);
    put(block, &at, 1, g->other_information);
    put(block, &at, 15, g->reserved);
    parity = nr_parity(block, bits, parity_of_ones()) ^ SYSTEM_INFORMATION;
    put(block, &at, NR_PARITY_BITS, (int)parity);
    nr_polar_encode(&polar, block, sent);
    lte_gold_sequence((uint32_t)pci, polar.sent_bits, c);
    for (i = 0; i < polar.sent_bits; i++)
        soft[i] = sent[i] ^ c[i] ? -1.0f : 1.0f;
}

int nr_assignment_decode(const float *soft, const struct nr_control_set *set,
                         int pci, const struct nr_control_candidate *candidate,
                         struct nr_assignment *out) {
    uint8_t block[NR_POLAR_BLOCK_MAX], c[NR_CONTROL_SOFT_MAX];
    float mine[NR_CONTROL_SOFT_MAX];
    struct nr_assignment g;
    struct nr_polar polar;
    int at = 0, i, value;

    if (!assignment_code(set, candidate, &polar))
        return 0;
    lte_gold_sequence((uint32_t)pci, polar.sent_bits, c);
    for (i = 0; i < polar.sent_bits; i++)
        mine[i] = c[i] ? -soft[i] : soft[i];
    if (!nr_polar_decode(&polar, mine, parity_of_ones(), SYSTEM_INFORMATION,
                         block))
        return 0;
    value = take(block, &at, allocation_bits(set->blocks));
    g.time_allocation = take(block, &at, 4);
    g.interleaved = take(block, &at, 1);
    g.modulation_coding = take(block, &at, 5);
    g.redundancy_version = take(block, &at, 2);
    g.other_information = take(block, &at, 1);
    g.reserved = take(block, &at, 15);
    if (!allocation_read(value, set->blocks, &g))
        return 0;
    *out = g;
    return 1;
}
