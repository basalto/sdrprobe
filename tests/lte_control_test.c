#include "check.h"

#include "tech/lte_control.h"
#include "tech/lte_mib.h"
#include "tech/lte_turbo.h"

/*
 * The control region's arithmetic. Almost all of it is transcribed, and an
 * encoder built on the same transcription agrees with any mistake in it, so
 * what is asserted here is what the numbers have to satisfy whoever wrote
 * them down: every element used once, every block inside its cell, every size
 * one the turbo code has.
 */

static const int widths[6] = {6, 15, 25, 50, 75, 100};

static uint32_t seed = 1;
static uint32_t next_random(void) {
    seed = seed * 1103515245u + 12345u;
    return seed >> 16;
}

/* The lengths handsets look for, which are quoted everywhere and were not
   computed here. */
static void test_message_lengths(void) {
    static const int full[6] = {21, 22, 25, 27, 27, 28};
    static const int compact[6] = {8, 10, 12, 13, 14, 15};
    int i;

    for (i = 0; i < 6; i++) {
        check_int("format 1A length", lte_dci_bits(LTE_DCI_1A, widths[i]),
                  full[i]);
        check_int("format 1C length", lte_dci_bits(LTE_DCI_1C, widths[i]),
                  compact[i]);
    }
}

static void test_every_group_is_used_once(void) {
    static struct lte_reg regs[LTE_MAX_REGS];
    static const int pcis[] = {0, 1, 300, 330, 503};
    static const int ports[] = {1, 2, 4}, sixths[] = {1, 3, 6, 12};
    int w, p, a, s, cfi, extended;

    for (w = 0; w < 6; w++)
    for (p = 0; p < 5; p++)
    for (a = 0; a < 3; a++)
    for (s = 0; s < 4; s++)
    for (extended = 0; extended < 2; extended++)
    for (cfi = 1; cfi <= 3; cfi++) {
        struct lte_control_config cfg = {pcis[p], widths[w], ports[a],
                                         sixths[s], extended};
        static uint8_t used[4][LTE_MAX_SUBCARRIERS];
        int symbols = lte_control_symbols(cfg.prb, cfi), usable = 0, spare;
        int count = lte_control_layout(&cfg, cfi, regs), first[4], n, i, l, k;
        int groups = (int)ceil(sixths[s] / 6.0 * cfg.prb / 8.0), bad = 0;

        memset(used, 0, sizeof(used));
        lte_cfi_groups(&cfg, first);
        for (n = 0; n < 4; n++) {
            struct lte_reg reg;
            lte_reg_at(&cfg, 0, first[n], &reg);
            for (i = 0; i < 4; i++)
                bad += used[0][reg.subcarrier[i]]++;
        }
        for (n = 0; n < count; n++)
            for (i = 0; i < 4; i++) {
                k = regs[n].subcarrier[i];
                bad += used[regs[n].symbol][k]++;
                bad += lte_is_reference(&cfg, regs[n].symbol, k, 1);
            }
        check_msg(!bad, "cell %d, %d blocks, %d ports, cfi %d: %d elements "
                  "used twice or on a reference\n", cfg.pci, cfg.prb,
                  cfg.ports, cfi, bad);
        /* What nobody claimed is the acknowledgement channel, three groups of
           four elements for each of its own. Extended, a third of it is in
           each of three symbols whether or not they are control. */
        for (l = 0; l < symbols; l++)
            for (k = 0; k < cfg.prb * LTE_SC_PER_PRB; k++)
                usable += !lte_is_reference(&cfg, l, k, 1) && !used[l][k];
        spare = extended ? 4 * groups * (symbols < 3 ? symbols : 3)
                         : 12 * groups;
        check_msg(usable == spare, "cell %d, %d blocks, %d ports, cfi %d: %d "
                  "elements left over, expected %d\n", cfg.pci, cfg.prb,
                  cfg.ports, cfi, usable, spare);
    }
}

static void test_distributed_blocks(void) {
    /* 36.211 section 6.2.3.2's own worked widths. */
    static const int counts[6][2] = {{6, 0}, {14, 0}, {24, 0},
                                     {46, 36}, {64, 64}, {96, 96}};
    int w, gap2, slot, v;

    for (w = 0; w < 6; w++)
        for (gap2 = 0; gap2 < 2; gap2++) {
            int n = lte_vrb_count(widths[w], gap2), together = 0;
            check_int("distributed blocks", n, counts[w][gap2]);
            for (slot = 0; slot < 2; slot++) {
                int used[LTE_MAX_PRB] = {0}, bad = 0;
                for (v = 0; v < n; v++) {
                    int at = lte_vrb_to_prb(widths[w], gap2, v, slot);
                    if (at < 0 || at >= widths[w])
                        bad++;
                    else
                        bad += used[at]++;
                }
                check_msg(!bad, "%d blocks, gap %d, slot %d: %d outside the "
                          "cell or taken twice\n", widths[w], gap2 + 1, slot,
                          bad);
            }
            /* The two slots are the point of it: a gap apart, always. */
            for (v = 0; v < n; v++)
                together += abs(lte_vrb_to_prb(widths[w], gap2, v, 0) -
                                lte_vrb_to_prb(widths[w], gap2, v, 1)) !=
                            lte_vrb_gap(widths[w], gap2);
            check_int("blocks whose slots are not a gap apart", together, 0);
        }
    check_int("a block past the last", lte_vrb_to_prb(50, 0, 46, 0), -1);
}

static void test_resource_values(void) {
    int w, start, length, s, l;

    for (w = 0; w < 6; w++) {
        int n = widths[w], bad = 0, highest = 0;
        for (start = 0; start < n; start++)
            for (length = 1; start + length <= n; length++) {
                int riv = lte_riv_encode(n, start, length);
                if (riv > highest)
                    highest = riv;
                if (!lte_riv_decode(n, riv, &s, &l) || s != start ||
                    l != length)
                    bad++;
            }
        check_int("allocations that do not come back", bad, 0);
        check_int("the values are dense", highest, n * (n + 1) / 2 - 1);
        check_true("one past the last is refused",
                   !lte_riv_decode(n, n * (n + 1) / 2, &s, &l));
    }
}

/* LTE's transport sizes were chosen so that a block and its parity fill a
   turbo block exactly. A digit wrong in either table is very unlikely to. */
static void test_transport_sizes(void) {
    uint8_t bits[LTE_DCI_MAX_BITS];
    struct lte_assignment a;
    int column, mcs, last, i;

    for (column = 0; column < 2; column++)
        for (mcs = 0, last = 0; mcs < 27; mcs++) {
            memset(bits, 0, sizeof(bits));
            bits[0] = 1;
            for (i = 0; i < 5; i++)
                bits[13 + i] = (uint8_t)((mcs >> (4 - i)) & 1);
            bits[25] = (uint8_t)column;
            check_true("an assignment", lte_assignment_parse(LTE_DCI_1A, bits,
                                                             50, &a));
            check_int("size with parity is a turbo size",
                      lte_turbo_fit(a.transport_bits + 24),
                      a.transport_bits + 24);
            check_true("sizes rise", a.transport_bits > last);
            last = a.transport_bits;
        }
    for (mcs = 0, last = 0; mcs < 32; mcs++) {
        memset(bits, 0, sizeof(bits));
        for (i = 0; i < 5; i++)
            bits[8 + i] = (uint8_t)((mcs >> (4 - i)) & 1);
        check_true("a compact assignment",
                   lte_assignment_parse(LTE_DCI_1C, bits, 50, &a));
        check_int("compact size with parity is a turbo size",
                  lte_turbo_fit(a.transport_bits + 24), a.transport_bits + 24);
        check_true("compact sizes rise", a.transport_bits > last);
        last = a.transport_bits;
    }
    memset(bits, 0, sizeof(bits));
    check_true("format 0 is not an assignment",
               !lte_assignment_parse(LTE_DCI_1A, bits, 50, &a));
}

/* The code is the broadcast channel's, which has decoded on air, at another
   length. At its length the two have to agree bit for bit: 24 bits, and two
   ports mask the parity with ones just as system information does. */
static void test_the_code_is_the_broadcast_channels(void) {
    uint8_t block[LTE_MIB_BLOCK_BITS], coded[LTE_MIB_CODED_BITS];
    uint8_t theirs[LTE_MIB_RATE_MATCHED_BITS], ours[LTE_MIB_RATE_MATCHED_BITS];
    int i, round;

    for (round = 0; round < 8; round++) {
        for (i = 0; i < LTE_MIB_BITS; i++)
            block[i] = (uint8_t)(next_random() & 1u);
        lte_mib_parity(block, 2, block + LTE_MIB_BITS);
        lte_mib_convolutional_encode(block, coded);
        lte_mib_rate_match(coded, theirs);
        lte_dci_encode(block, LTE_MIB_BITS, LTE_SI_RNTI, ours,
                       LTE_MIB_RATE_MATCHED_BITS);
        check_true("the same coded bits",
                   !memcmp(ours, theirs, sizeof(ours)));
    }
}

static void test_a_message_through_noise(void) {
    static const int levels[2] = {4, 8};
    int w, f, l, round, wrong_address = 0;

    for (w = 0; w < 6; w++)
        for (f = 0; f < 2; f++)
            for (l = 0; l < 2; l++) {
                int n = lte_dci_bits((enum lte_dci_format)f, widths[w]);
                int coded = levels[l] * LTE_BITS_PER_CCE, i, good = 0;
                for (round = 0; round < 20; round++) {
                    uint8_t sent[LTE_DCI_MAX_BITS], out[8 * LTE_BITS_PER_CCE];
                    uint8_t got[LTE_DCI_MAX_BITS];
                    float soft[8 * LTE_BITS_PER_CCE];
                    for (i = 0; i < n; i++)
                        sent[i] = (uint8_t)(next_random() & 1u);
                    lte_dci_encode(sent, n, LTE_SI_RNTI, out, coded);
                    for (i = 0; i < coded; i++)
                        soft[i] = (out[i] ? -1.0f : 1.0f) +
                                  (float)((int)(next_random() % 2001u) - 1000) /
                                      700.0f;
                    good += lte_dci_decode(soft, coded, n, LTE_SI_RNTI, got) &&
                            !memcmp(got, sent, (size_t)n);
                    wrong_address += lte_dci_decode(soft, coded, n, 0x1234,
                                                    got);
                }
                check_int("messages through noise", good, 20);
            }
    check_int("messages read at another address", wrong_address, 0);
}

static void test_the_common_search_space(void) {
    int first[LTE_COMMON_CANDIDATES], level[LTE_COMMON_CANDIDATES], c;

    check_int("a full region", lte_common_candidates(40, first, level), 6);
    for (c = 0; c < 6; c++)
        check_true("within the first sixteen", first[c] + level[c] <= 16);
    /* A six-block cell with one element group to spare. */
    check_int("five elements", lte_common_candidates(5, first, level), 1);
    check_int("none", lte_common_candidates(3, first, level), 0);
}

int main(void) {
    test_message_lengths();
    test_every_group_is_used_once();
    test_distributed_blocks();
    test_resource_values();
    test_transport_sizes();
    test_the_code_is_the_broadcast_channels();
    test_a_message_through_noise();
    test_the_common_search_space();
    return check_report("LTE control region: layout, messages, assignments");
}
