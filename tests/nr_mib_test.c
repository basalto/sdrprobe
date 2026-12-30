/*
 * 5G's Master Information Block, out to soft bits and back.
 *
 * What this cannot say is that the tables are 5G's, since both directions
 * share them. check-pipelines says that, over a recording.
 */
#include <string.h>

#include "check.h"
#include "tech/nr_mib.h"

static unsigned int seed;

static float noise(void) {
    float sum = 0.0f;
    int k;

    /* One draw to a statement: two in an argument list have no order. */
    for (k = 0; k < 6; k++) {
        seed = seed * 1664525u + 1013904223u;
        sum += (float)(seed >> 8) / 16777216.0f - 0.5f;
    }
    return sum * 1.41421f;       /* of variance one */
}

static void check_message(const struct nr_mib *got, const struct nr_mib *sent) {
    /* All ints, so there is nothing between the fields to differ. */
    check_true("every field", !memcmp(got, sent, sizeof(*got)));
    check_int("frame", got->frame_number, sent->frame_number);
    check_int("half", got->second_half, sent->second_half);
    check_int("block", got->block_index, sent->block_index);
}

/* Every field at both its ends. The frame number goes through all its low bits
   as well, since two of them choose the scrambling of everything else. */
static void test_round_trip(void) {
    static const int cells[] = { 0, 3, 402, 1007 };
    float soft[NR_MIB_SOFT_BITS];
    struct nr_mib got;
    size_t c;
    int k;

    for (c = 0; c < sizeof(cells) / sizeof(cells[0]); c++)
        for (k = 0; k < 32; k++) {
            struct nr_mib sent = { 0 };

            sent.frame_number = k < 16 ? k : 992 + k;
            sent.second_half = k & 1;
            sent.block_index = k & 7;
            sent.subcarrier_offset = 31 - k;
            sent.common_spacing_khz = k & 1 ? 30 : 15;
            sent.first_dmrs_symbol = k & 2 ? 3 : 2;
            sent.control_set = k & 15;
            sent.search_space = 15 - (k & 15);
            sent.barred = (k >> 2) & 1;
            sent.same_frequency_allowed = (k >> 3) & 1;
            nr_mib_encode(&sent, cells[c], soft);
            check_true("reads", nr_mib_decode(soft, cells[c],
                                              sent.block_index, &got));
            check_message(&got, &sent);
        }
}

static const struct nr_mib usual = { 448, 0, 3, 4, 30, 2, 12, 5, 0, 1 };

/* Wrong about whose it is or which block, there is no message. */
static void test_the_scrambling_is_the_cells(void) {
    float soft[NR_MIB_SOFT_BITS];
    struct nr_mib got;
    int k;

    nr_mib_encode(&usual, 402, soft);
    check_true("another cell", !nr_mib_decode(soft, 403, 3, &got));
    for (k = 0; k < 8; k++)
        check_int("only its own block", nr_mib_decode(soft, 402, k, &got),
                  k == 3);
}

/* Measured: 184 of 200 at -9 dB and all of 200 at -7. The code's strength is
   what a wrong set of carrying places would cost first. */
static void test_under_noise(void) {
    float sent[NR_MIB_SOFT_BITS], heard[NR_MIB_SOFT_BITS];
    struct nr_mib got;
    int k, n, read = 0;

    seed = 5;
    nr_mib_encode(&usual, 402, sent);
    for (k = 0; k < 100; k++) {
        for (n = 0; n < NR_MIB_SOFT_BITS; n++)
            heard[n] = 0.355f * sent[n] + noise();   /* -9 dB */
        if (!nr_mib_decode(heard, 402, 3, &got))
            continue;
        read++;
        check_message(&got, &usual);
    }
    check_msg(read >= 80, "%d of 100 at -9 dB\n", read);
}

static void test_nothing_from_nothing(void) {
    float soft[NR_MIB_SOFT_BITS] = { 0 };
    struct nr_mib got;
    int k, n;

    /* Silence decodes to all zeros, whose parity is zero. */
    check_true("silence", !nr_mib_decode(soft, 402, 0, &got));
    seed = 9;
    for (k = 0; k < 300; k++) {
        for (n = 0; n < NR_MIB_SOFT_BITS; n++)
            soft[n] = noise();
        check_true("noise", !nr_mib_decode(soft, k, k & 7, &got));
    }
    check_true("no such cell", !nr_mib_decode(soft, 1008, 0, &got));
    check_true("no such block", !nr_mib_decode(soft, 0, 8, &got));
}

static void test_whether_there_is_sib1(void) {
    struct nr_mib mib = usual;

    check_true("within a block", nr_mib_has_sib1(&mib));
    mib.subcarrier_offset = 23;
    check_true("the last that means one", nr_mib_has_sib1(&mib));
    mib.subcarrier_offset = 24;
    check_true("past it", !nr_mib_has_sib1(&mib));
}

int main(void) {
    test_round_trip();
    test_the_scrambling_is_the_cells();
    test_under_noise();
    test_nothing_from_nothing();
    test_whether_there_is_sib1();
    return check_report("5G's Master Information Block, coded and read");
}
