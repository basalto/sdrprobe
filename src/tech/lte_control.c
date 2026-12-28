#include "tech/lte_control.h"

#include <string.h>

int lte_control_config_valid(const struct lte_control_config *cfg) {
    if (!cfg || cfg->pci < 0 || cfg->pci > 503)
        return 0;
    if (cfg->prb != 6 && cfg->prb != 15 && cfg->prb != 25 && cfg->prb != 50 &&
        cfg->prb != 75 && cfg->prb != 100)
        return 0;
    if (cfg->ports != 1 && cfg->ports != 2 && cfg->ports != 4)
        return 0;
    return cfg->phich_sixths == 1 || cfg->phich_sixths == 3 ||
           cfg->phich_sixths == 6 || cfg->phich_sixths == 12;
}

/* ------------------------------------------------------------------ */
/* Where the elements are.                                             */
/* ------------------------------------------------------------------ */

int lte_is_reference(const struct lte_control_config *cfg, int symbol,
                     int subcarrier, int as_control) {
    int ports = as_control && cfg->ports == 1 ? 2 : cfg->ports;
    int in_slot = symbol % 7;

    if (in_slot == 0 || in_slot == 4) {
        if (ports == 1)
            return subcarrier % 6 == (cfg->pci + (in_slot ? 3 : 0)) % 6;
        return subcarrier % 3 == cfg->pci % 3;
    }
    return in_slot == 1 && ports == 4 && subcarrier % 3 == cfg->pci % 3;
}

int lte_control_symbols(int prb, int cfi) {
    return prb <= 10 ? cfi + 1 : cfi;
}

void lte_cfi_codeword(int cfi, uint8_t bits[LTE_CFI_BITS]) {
    static const uint8_t cycle[3][3] = { {0, 1, 1}, {1, 0, 1}, {1, 1, 0} };
    int i;

    for (i = 0; i < LTE_CFI_BITS; i++)
        bits[i] = cycle[cfi - 1][i % 3];
}

void lte_cfi_groups(const struct lte_control_config *cfg, int first[4]) {
    int width = cfg->prb * LTE_SC_PER_PRB;
    int base = 6 * (cfg->pci % (2 * cfg->prb));
    int i;

    for (i = 0; i < 4; i++)
        first[i] = (base + (i * cfg->prb / 2) * 6) % width;
}

/* How many subcarriers one group spans in a control symbol. */
static int group_span(const struct lte_control_config *cfg, int symbol) {
    return symbol == 0 || (symbol == 1 && cfg->ports == 4) ? 6 : 4;
}

void lte_reg_at(const struct lte_control_config *cfg, int symbol, int first,
                struct lte_reg *out) {
    int span = group_span(cfg, symbol), k, n = 0;

    out->symbol = symbol;
    for (k = first; k < first + span && n < 4; k++)
        if (!lte_is_reference(cfg, symbol, k, 1))
            out->subcarrier[n++] = k;
}

/* The column permutation of the convolutional sub-block interleaver (36.212
   table 5.1.4-2), which the control channel's groups go through as well. */
static const int column_order[32] = {
    1, 17, 9, 25, 5, 21, 13, 29, 3, 19, 11, 27, 7, 23, 15, 31,
    0, 16, 8, 24, 4, 20, 12, 28, 2, 18, 10, 26, 6, 22, 14, 30
};

/* order[j] is which of `count` inputs comes out j-th. The padding goes in
   front and never comes out. */
static void interleave_order(int count, int *order) {
    int rows = (count + 31) / 32, padding = rows * 32 - count;
    int column, row, written = 0;

    for (column = 0; column < 32; column++)
        for (row = 0; row < rows; row++) {
            int source = row * 32 + column_order[column];
            if (source >= padding)
                order[written++] = source - padding;
        }
}

int lte_control_layout(const struct lte_control_config *cfg, int cfi,
                       struct lte_reg out[LTE_MAX_REGS]) {
    /* Taken by the format indicator or the acknowledgement channel, by the
       group's index within its symbol. */
    uint8_t taken[4][LTE_MAX_SUBCARRIERS / 4];
    int order[LTE_MAX_REGS];
    int free_groups[3][LTE_MAX_SUBCARRIERS / 4], free_count[3];
    int width, symbols, groups, first[4];
    int i, k, m, symbol, count = 0, at = 0;

    if (!lte_control_config_valid(cfg) || cfi < 1 || cfi > 3)
        return 0;
    width = cfg->prb * LTE_SC_PER_PRB;
    symbols = lte_control_symbols(cfg->prb, cfi);
    memset(taken, 0, sizeof(taken));

    lte_cfi_groups(cfg, first);
    for (i = 0; i < 4; i++)
        taken[0][first[i] / 6] = 1;

    /* The acknowledgement channel is placed among what the format indicator
       left, counted before any of it is placed. */
    for (symbol = 0; symbol < 3; symbol++) {
        int span = group_span(cfg, symbol);
        free_count[symbol] = 0;
        for (k = 0; k < width / span; k++)
            if (!taken[symbol][k])
                free_groups[symbol][free_count[symbol]++] = k;
    }
    groups = (cfg->phich_sixths * cfg->prb + 47) / 48;
    for (m = 0; m < groups; m++)
        for (i = 0; i < 3; i++) {
            int l = cfg->phich_extended ? i : 0, n = free_count[l];
            int which = (cfg->pci * n / free_count[0] + m + i * n / 3) % n;
            taken[l][free_groups[l][which]] = 1;
        }

    for (symbol = 0; symbol < symbols; symbol++) {
        int span = group_span(cfg, symbol);
        for (k = 0; k < width / span; k++)
            count += !taken[symbol][k];
    }
    interleave_order(count, order);

    /*
     * Groups are numbered along frequency first and time second: lowest
     * subcarrier, then symbol. Number `at` carries the element the
     * interleaver put there, after a cyclic shift by the cell's identity.
     */
    for (k = 0; k < width; k++)
        for (symbol = 0; symbol < symbols; symbol++) {
            int span = group_span(cfg, symbol);
            if (k % span || taken[symbol][k / span])
                continue;
            lte_reg_at(cfg, symbol, k,
                       &out[order[(at + cfg->pci) % count]]);
            at++;
        }
    return count;
}

int lte_common_candidates(int cces, int first[LTE_COMMON_CANDIDATES],
                          int level[LTE_COMMON_CANDIDATES]) {
    int size, m, count = 0;

    for (size = 4; size <= 8; size *= 2)
        for (m = 0; m < 16 / size; m++) {
            /* Beyond this the standard's modulo comes round to one already
               listed. */
            if (m >= cces / size)
                break;
            first[count] = m * size;
            level[count++] = size;
        }
    return count;
}

/* ------------------------------------------------------------------ */
/* The code a control message is sent in.                              */
/* ------------------------------------------------------------------ */

#define STATES 64

/* The register holds the six previous bits, the most recent lowest; the
   generators are 133, 171 and 165 octal. As lte_mib.c's, which
   check-lte-control compares it with. */
static void encoder_step(int state, int input, int output[3]) {
    int s1 = state & 1, s2 = (state >> 1) & 1, s3 = (state >> 2) & 1;
    int s4 = (state >> 3) & 1, s5 = (state >> 4) & 1, s6 = (state >> 5) & 1;

    output[0] = input ^ s2 ^ s3 ^ s5 ^ s6;
    output[1] = input ^ s1 ^ s2 ^ s3 ^ s6;
    output[2] = input ^ s1 ^ s2 ^ s4 ^ s6;
}

static unsigned int crc16(const uint8_t *bits, int count) {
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

void lte_dci_encode(const uint8_t *bits, int count, unsigned int rnti,
                    uint8_t *out, int coded_bits) {
    uint8_t block[LTE_DCI_MAX_BLOCK], coded[3][LTE_DCI_MAX_BLOCK];
    int order[LTE_DCI_MAX_BLOCK];
    unsigned int parity = crc16(bits, count) ^ rnti;
    int length = count + 16, state = 0, i;

    memcpy(block, bits, (size_t)count);
    for (i = 0; i < 16; i++)
        block[count + i] = (uint8_t)((parity >> (15 - i)) & 1u);
    for (i = 0; i < 6; i++)
        state |= block[length - 1 - i] << i;
    for (i = 0; i < length; i++) {
        int output[3], s;
        encoder_step(state, block[i], output);
        for (s = 0; s < 3; s++)
            coded[s][i] = (uint8_t)output[s];
        state = ((state << 1) | block[i]) & (STATES - 1);
    }
    interleave_order(length, order);
    for (i = 0; i < coded_bits; i++) {
        int at = i % (3 * length);
        out[i] = coded[at / length][order[at % length]];
    }
}

int lte_dci_decode(const float *soft, int coded_bits, int count,
                   unsigned int rnti, uint8_t *bits) {
    /* Once round to forget the start, once to keep, once to settle the end. */
    enum { LAPS = 3 };
    float coded[LTE_DCI_MAX_BLOCK][3], metric[STATES], branch[STATES][2][3];
    uint8_t survivor[LAPS * LTE_DCI_MAX_BLOCK][STATES];
    uint8_t block[LTE_DCI_MAX_BLOCK];
    int order[LTE_DCI_MAX_BLOCK];
    int length = count + 16, state, input, i, best = 0;
    unsigned int parity = 0;

    if (count < 1 || count > LTE_DCI_MAX_BITS)
        return 0;
    memset(coded, 0, sizeof(coded));
    interleave_order(length, order);
    for (i = 0; i < coded_bits; i++) {
        int at = i % (3 * length);
        coded[order[at % length]][at / length] += soft[i];
    }

    for (state = 0; state < STATES; state++) {
        metric[state] = 0.0f;
        for (input = 0; input < 2; input++) {
            int output[3], s;
            encoder_step(state, input, output);
            for (s = 0; s < 3; s++)
                branch[state][input][s] = output[s] ? -1.0f : 1.0f;
        }
    }
    for (i = 0; i < LAPS * length; i++) {
        const float *c = coded[i % length];
        float next[STATES];
        for (state = 0; state < STATES; state++) {
            /* Two states lead here, differing in the bit that falls out. */
            int bit = state & 1, a = state >> 1, b = a | (STATES / 2);
            float via_a = metric[a] + branch[a][bit][0] * c[0] +
                          branch[a][bit][1] * c[1] + branch[a][bit][2] * c[2];
            float via_b = metric[b] + branch[b][bit][0] * c[0] +
                          branch[b][bit][1] * c[1] + branch[b][bit][2] * c[2];
            next[state] = via_a >= via_b ? via_a : via_b;
            survivor[i][state] = (uint8_t)(via_a >= via_b ? a : b);
        }
        memcpy(metric, next, sizeof(metric));
    }
    for (state = 1; state < STATES; state++)
        if (metric[state] > metric[best])
            best = state;
    for (i = LAPS * length - 1, state = best; i >= length; i--) {
        if (i < 2 * length)
            block[i - length] = (uint8_t)(state & 1);
        state = survivor[i][state];
    }

    for (i = 0; i < 16; i++)
        parity = (parity << 1) | block[count + i];
    if ((crc16(block, count) ^ parity) != rnti)
        return 0;
    memcpy(bits, block, (size_t)count);
    return 1;
}

/* ------------------------------------------------------------------ */
/* What the message assigns.                                           */
/* ------------------------------------------------------------------ */

static int bits_for(int values) {
    int bits = 0;
    while ((1 << bits) < values)
        bits++;
    return bits;
}

static int compact_step(int prb) { return prb < 50 ? 2 : 4; }

int lte_dci_bits(enum lte_dci_format format, int prb) {
    if (format == LTE_DCI_1A) {
        /* Lengths a receiver could mistake for another aggregation level. */
        static const int ambiguous[] = {12, 14, 16, 20, 24, 26, 32, 40, 44, 56};
        int bits = 15 + bits_for(prb * (prb + 1) / 2);
        size_t i;
        for (i = 0; i < sizeof(ambiguous) / sizeof(ambiguous[0]); i++)
            if (bits == ambiguous[i])
                return bits + 1;
        return bits;
    } else {
        int units = lte_vrb_count(prb, 0) / compact_step(prb);
        return (prb >= 50) + bits_for(units * (units + 1) / 2) + 5;
    }
}

/* 36.211 table 6.2.3.2-1. */
int lte_vrb_gap(int prb, int gap2) {
    if (gap2)
        return prb < 50 ? 0 : prb < 64 ? 9 : 16;
    if (prb <= 10) return (prb + 1) / 2;
    if (prb == 11) return 4;
    if (prb <= 19) return 8;
    if (prb <= 26) return 12;
    if (prb <= 44) return 18;
    if (prb <= 63) return 27;
    if (prb <= 79) return 32;
    return 48;
}

int lte_vrb_count(int prb, int gap2) {
    int gap = lte_vrb_gap(prb, gap2);

    if (gap2)
        return gap ? prb / (2 * gap) * 2 * gap : 0;
    return 2 * (gap < prb - gap ? gap : prb - gap);
}

int lte_vrb_to_prb(int prb, int gap2, int vrb, int slot) {
    int gap = lte_vrb_gap(prb, gap2);
    /* What one round of the interleaver takes: every distributed block under
       the first gap, twice the gap under the second. */
    int unit = gap2 ? 2 * gap : lte_vrb_count(prb, 0);
    int group = prb <= 10 ? 1 : prb <= 26 ? 2 : prb <= 63 ? 3 : 4;
    int rows, nulls, in, base, at;

    if (!unit || vrb < 0 || vrb >= lte_vrb_count(prb, gap2))
        return -1;
    rows = (unit + 4 * group - 1) / (4 * group) * group;
    nulls = 4 * rows - unit;
    in = vrb % unit;
    base = vrb - in;
    if (nulls && in >= unit - nulls)
        at = 2 * rows * (in % 2) + in / 2 - rows + (in % 2 ? 0 : nulls / 2);
    else {
        at = rows * (in % 4) + in / 4;
        if (nulls && in % 4 >= 2)
            at -= nulls / 2;
    }
    if (slot)
        at = (at + unit / 2) % unit;
    if (at >= unit / 2)
        at += gap - unit / 2;
    return base + at;
}

int lte_riv_encode(int blocks, int start, int length) {
    if (length - 1 <= blocks / 2)
        return blocks * (length - 1) + start;
    return blocks * (blocks - length + 1) + (blocks - 1 - start);
}

int lte_riv_decode(int blocks, int riv, int *start, int *length) {
    int l, s;

    if (blocks < 1 || riv < 0 || riv >= blocks * (blocks + 1) / 2)
        return 0;
    l = riv / blocks + 1;
    s = riv % blocks;
    if (l + s > blocks) {
        l = blocks - l + 2;
        s = blocks - 1 - s;
    }
    *start = s;
    *length = l;
    return 1;
}

/* 36.213 table 7.1.7.2.1-1, its columns for two and three blocks, which is
   all format 1A uses for system information; and table 7.1.7.2.3-1. */
static const int sizes_1a[2][27] = {
    {32, 56, 72, 104, 120, 144, 176, 224, 256, 296, 328, 376, 440, 488, 552,
     600, 632, 696, 776, 840, 904, 1000, 1064, 1128, 1192, 1256, 1480},
    {56, 88, 144, 176, 208, 224, 256, 328, 392, 456, 504, 584, 680, 744, 840,
     904, 968, 1064, 1160, 1288, 1384, 1480, 1608, 1736, 1800, 1864, 2216}
};
static const int sizes_1c[32] = {
    40, 56, 72, 120, 136, 144, 176, 208, 224, 256, 280, 296, 328, 336, 392,
    488, 552, 600, 632, 696, 776, 840, 904, 1000, 1064, 1128, 1224, 1288,
    1384, 1480, 1608, 1736
};

static int take(const uint8_t *bits, int *at, int count) {
    int value = 0;
    while (count--)
        value = (value << 1) | bits[(*at)++];
    return value;
}

int lte_assignment_parse(enum lte_dci_format format, const uint8_t *bits,
                         int prb, struct lte_assignment *out) {
    int at = 0, start, length, limit, slot, i;

    memset(out, 0, sizeof(*out));
    out->format = format;
    if (format == LTE_DCI_1A) {
        int riv, mcs, ndi, tpc;

        /* A zero here is format 0, the same length and an uplink grant. */
        if (!take(bits, &at, 1))
            return 0;
        out->distributed = take(bits, &at, 1);
        riv = take(bits, &at, bits_for(prb * (prb + 1) / 2));
        mcs = take(bits, &at, 5);
        at += 3;                       /* the retransmission process, unused */
        ndi = take(bits, &at, 1);
        out->redundancy = take(bits, &at, 2);
        tpc = take(bits, &at, 2);
        /* Neither has its usual meaning in a broadcast: one is the gap, the
           other which column of the size table is meant. */
        out->gap2 = out->distributed && prb >= 50 && ndi;
        if (mcs > 26 || !lte_riv_decode(prb, riv, &start, &length))
            return 0;
        out->transport_bits = sizes_1a[tpc & 1][mcs];
    } else {
        int step = compact_step(prb), units = lte_vrb_count(prb, 0) / step;
        int riv;

        out->distributed = 1;
        out->gap2 = prb >= 50 ? take(bits, &at, 1) : 0;
        riv = take(bits, &at, bits_for(units * (units + 1) / 2));
        units = lte_vrb_count(prb, out->gap2) / step;
        if (!lte_riv_decode(units, riv, &start, &length))
            return 0;
        start *= step;
        length *= step;
        out->transport_bits = sizes_1c[take(bits, &at, 5)];
        out->redundancy = -1;
    }
    limit = out->distributed ? lte_vrb_count(prb, out->gap2) : prb;
    if (start + length > limit)
        return 0;
    out->count = length;
    for (slot = 0; slot < 2; slot++)
        for (i = 0; i < length; i++)
            out->prb[slot][i] =
                out->distributed
                    ? lte_vrb_to_prb(prb, out->gap2, start + i, slot)
                    : start + i;
    return 1;
}

int lte_data_subcarriers(const struct lte_control_config *cfg, int cfi,
                         const struct lte_assignment *a, int symbol,
                         int out[LTE_MAX_SUBCARRIERS]) {
    uint8_t mine[LTE_MAX_PRB] = {0};
    int middle = cfg->prb * LTE_SC_PER_PRB / 2, i, k, count = 0;

    if (symbol < lte_control_symbols(cfg->prb, cfi))
        return 0;
    for (i = 0; i < a->count; i++)
        mine[a->prb[symbol / 7][i]] = 1;
    for (k = 0; k < cfg->prb * LTE_SC_PER_PRB; k++) {
        if (!mine[k / LTE_SC_PER_PRB] || lte_is_reference(cfg, symbol, k, 0))
            continue;
        /* The two synchronisation signals and the guard beside them, which
           subframe 5 carries as subframe 0 does. */
        if ((symbol == 5 || symbol == 6) && k >= middle - 36 && k < middle + 36)
            continue;
        out[count++] = k;
    }
    return count;
}
