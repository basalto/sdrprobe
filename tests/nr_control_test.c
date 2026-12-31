/*
 * 5G's polar code, and control resource set 0 with the message in it: layout
 * and coding, no samples.
 *
 * Both directions share the tables, so this cannot say they are 5G's. The
 * recording in check-nr-sib1 does.
 */
#include <string.h>

#include "check.h"
#include "tech/nr_control.h"
#include "tech/nr_polar.h"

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

static void test_the_code(void) {
    static const int sent[] = { 289, 432, 500, 512, 513, 864, 1728 };
    size_t s;
    int block;

    seed = 3;
    for (s = 0; s < sizeof(sent) / sizeof(sent[0]); s++)
        for (block = 36; block <= 120; block += 7) {
            uint8_t bits[NR_POLAR_BLOCK_MAX], got[NR_POLAR_BLOCK_MAX];
            uint8_t used[NR_POLAR_BLOCK_MAX] = { 0 }, coded[1728];
            float soft[1728];
            struct nr_polar p;
            uint32_t parity;
            int k, twice = 0;

            if (nr_polar_make(&p, block, sent[s]) < 0) {
                /* Too fast for this many bits, which would be shortened. */
                check_true("refused only when it would be shortened",
                           sent[s] < 512 && 16 * block > 7 * sent[s]);
                continue;
            }
            for (k = 0; k < block; k++) {
                twice |= used[p.spread[k]]++;
                twice |= k && p.carrying[k] <= p.carrying[k - 1];
            }
            check_true("every bit has a place of its own", !twice);
            for (k = 0; k < block - NR_PARITY_BITS; k++)
                bits[k] = noise() > 0.0f;
            parity = nr_parity(bits, block - NR_PARITY_BITS, 0x123456);
            for (k = 0; k < NR_PARITY_BITS; k++)
                bits[block - NR_PARITY_BITS + k] = (parity >> (23 - k)) & 1;
            check_int("a block with its parity leaves nothing",
                      (int)nr_parity(bits, block, 0x123456), 0);
            nr_polar_encode(&p, bits, coded);
            for (k = 0; k < sent[s]; k++)
                soft[k] = coded[k] ? -1.0f : 1.0f;
            check_int("reads", nr_polar_decode(&p, soft, 0x123456, 0, got), 1);
            check_true("what was sent", !memcmp(bits, got, (size_t)block));
        }
}

static void test_sizes_it_does_not_cover(void) {
    struct nr_polar p;

    check_int("a shorter code", nr_polar_make(&p, 63, 288), -1);
    check_int("a shorter block", nr_polar_make(&p, 35, 432), -1);
    check_int("a longer block", nr_polar_make(&p, 165, 1728), -1);
    check_int("one that would be shortened", nr_polar_make(&p, 150, 300), -1);
}

/* Between them the elements are the whole set, and none is in another. */
static void test_the_elements_share_the_set(void) {
    int which, pci, k, n;

    /* The sixteen at 30 kHz and the fifteen at 15. */
    for (which = 0; which < 31; which++)
        for (pci = 0; pci < 1008; pci += 101) {
            struct nr_control_candidate one = { 1, 0 };
            uint8_t in_use[NR_CONTROL_BLOCKS_MAX];
            int times[NR_CONTROL_BLOCKS_MAX] = { 0 }, even = 1;
            struct nr_control_set set;

            check_int("a set", nr_control_set_from(which < 16 ? 30 : 15,
                                                   which % 16, &set), 0);
            for (k = 0; k < set.blocks * set.symbols / 6; k++) {
                one.first = k;
                nr_control_blocks(&set, pci, &one, in_use);
                for (n = 0; n < NR_CONTROL_BLOCKS_MAX; n++)
                    times[n] += in_use[n];
            }
            for (n = 0; n < NR_CONTROL_BLOCKS_MAX; n++)
                even &= times[n] == (n < set.blocks);
            check_true("each block once", even);
        }
}

static void test_where_a_message_may_be(void) {
    struct nr_control_candidate found[NR_CONTROL_CANDIDATES_MAX];
    struct nr_control_set set;

    nr_control_set_from(30, 12, &set);
    check_int("48 wide", set.blocks, 48);
    check_int("one symbol", set.symbols, 1);
    check_int("16 below", set.below, 16);
    check_int("eight elements hold three", nr_control_candidates(&set, found),
              3);
    check_int("one of eight", found[0].elements, 8);
    check_int("two of four", found[1].elements, 4);
    check_int("the second half way", found[2].first, 4);
    nr_control_set_from(30, 13, &set);
    check_int("sixteen hold all seven", nr_control_candidates(&set, found), 7);
    check_int("a number that is none", nr_control_set_from(30, 16, &set), -1);

    /* The same number is another shape at 15 kHz. */
    nr_control_set_from(15, 7, &set);
    check_int("48 wide", set.blocks, 48);
    check_int("one symbol", set.symbols, 1);
    check_int("16 below", set.below, 16);
    nr_control_set_from(15, 14, &set);
    check_int("the widest", set.blocks, 96);
    check_int("sixteen, eight and four, and no more",
              nr_control_candidates(&set, found), 7);
    check_int("the last of the four", found[6].first, 36);
    check_int("one fewer of them", nr_control_set_from(15, 15, &set), -1);
    check_int("no other spacing", nr_control_set_from(60, 0, &set), -1);
}

static void test_when_it_is_sent(void) {
    struct nr_control_set set;
    struct nr_control_time at;

    nr_control_set_from(30, 12, &set);
    /* The three seen on air. */
    nr_control_time_from(5, 0, &set, &at);
    check_int("block 0", at.slot, 10);
    check_int("first symbol", at.symbol, 0);
    nr_control_time_from(5, 1, &set, &at);
    check_int("block 1 shares its slot", at.slot, 10);
    check_int("and comes after it", at.symbol, 1);
    nr_control_time_from(5, 5, &set, &at);
    check_int("block 5", at.slot, 12);
    check_int("in an even frame", at.odd_frame, 0);
    /* 7 ms and seven slots on is past the frame's end. */
    nr_control_time_from(6, 7, &set, &at);
    check_int("round into the next", at.slot, 1);
    check_int("which is odd", at.odd_frame, 1);
    check_int("no such block", nr_control_time_from(5, 8, &set, &at), -1);
    check_int("no such space", nr_control_time_from(16, 0, &set, &at), -1);

    /* A slot is a millisecond at 15 kHz, and a frame ten of them. */
    nr_control_set_from(15, 7, &set);
    nr_control_time_from(5, 3, &set, &at);
    check_int("5 ms and a slot", at.slot, 6);
    check_int("the second in it", at.symbol, 1);
    nr_control_time_from(9, 3, &set, &at);
    check_int("5 ms and six slots", at.slot, 1);
    check_int("is in the next frame", at.odd_frame, 1);
}

static const struct nr_assignment usual = { 12, 30, 0, 0, 1, 0, 0, 0 };
static const struct nr_control_candidate four = { 4, 4 };

static int same(const struct nr_assignment *a, const struct nr_assignment *b) {
    /* All ints, so there is nothing between the fields to differ. */
    return !memcmp(a, b, sizeof(*a));
}

/* Every run of blocks there is, and every other field at both its ends. */
static void test_every_assignment(void) {
    float soft[NR_CONTROL_SOFT_MAX];
    static const struct { int spacing, number; } sets[] = {
        { 30, 0 }, { 30, 13 }, { 15, 13 }
    };
    int number, first, blocks;

    for (number = 0; number < 3; number++) {
        struct nr_control_set set;

        nr_control_set_from(sets[number].spacing, sets[number].number, &set);
        for (blocks = 1; blocks <= set.blocks; blocks++)
            for (first = 0; first + blocks <= set.blocks; first++) {
                int odd = first & 1;
                struct nr_assignment got, sent = {
                    first, blocks, odd ? 15 : 0, !odd, odd ? 31 : 0,
                    odd ? 3 : 0, !odd, odd ? 0x7fff : 0
                };
                struct nr_control_candidate at = { odd ? 8 : 4, 0 };

                nr_assignment_encode(&sent, &set, 402, &at, soft);
                check_true("reads", nr_assignment_decode(soft, &set, 402, &at,
                                                    &got));
                check_true("every field", same(&got, &sent));
            }
    }
}

static void test_whose_it_is(void) {
    float soft[NR_CONTROL_SOFT_MAX];
    struct nr_control_set set;
    struct nr_assignment got;

    nr_control_set_from(30, 12, &set);
    nr_assignment_encode(&usual, &set, 402, &four, soft);
    check_true("its own", nr_assignment_decode(soft, &set, 402, &four, &got));
    check_true("not another cell's",
               !nr_assignment_decode(soft, &set, 403, &four, &got));
}

/* A few of the 65535 other addresses do pass: nr_polar.h says why. */
static void test_other_addresses(void) {
    uint8_t bits[63], coded[432], got[NR_POLAR_BLOCK_MAX];
    float soft[432];
    struct nr_polar p;
    uint32_t parity;
    int k, address, taken = 0;

    seed = 5;
    check_int("the size on air", nr_polar_make(&p, 63, 432), 0);
    for (k = 0; k < 39; k++)
        bits[k] = noise() > 0.0f;
    parity = nr_parity(bits, 39, 0);
    for (k = 0; k < NR_PARITY_BITS; k++)
        bits[39 + k] = (parity >> (23 - k)) & 1;
    nr_polar_encode(&p, bits, coded);
    for (k = 0; k < 432; k++)
        soft[k] = coded[k] ? -1.0f : 1.0f;
    for (address = 61; address < 65536; address += 61)
        taken += nr_polar_decode(&p, soft, 0, (uint16_t)address, got);
    check_msg(taken <= 3, "%d of 1074 other addresses taken\n", taken);
}

/* Measured over 200 of each: 198 read at -4 dB, 75 at -7 and none at -11. */
static void test_under_noise(void) {
    float sent[NR_CONTROL_SOFT_MAX], heard[NR_CONTROL_SOFT_MAX];
    struct nr_control_set set;
    struct nr_assignment got;
    int k, n, read = 0, wrong = 0, chance = 0;

    seed = 11;
    nr_control_set_from(30, 12, &set);
    nr_assignment_encode(&usual, &set, 402, &four, sent);
    for (k = 0; k < 100; k++) {
        for (n = 0; n < 4 * NR_ELEMENT_BITS; n++)
            heard[n] = 0.631f * sent[n] + noise();   /* -4 dB */
        if (!nr_assignment_decode(heard, &set, 402, &four, &got))
            continue;
        read++;
        wrong += !same(&got, &usual);
    }
    check_msg(read >= 95, "%d of 100 at -4 dB\n", read);
    check_int("none of them wrong", wrong, 0);
    for (k = 0; k < 300; k++) {
        for (n = 0; n < 4 * NR_ELEMENT_BITS; n++)
            heard[n] = noise();
        chance += nr_assignment_decode(heard, &set, k, &four, &got);
    }
    check_int("nothing in noise", chance, 0);
    memset(heard, 0, sizeof(heard));
    check_int("nor in silence",
              nr_assignment_decode(heard, &set, 402, &four, &got), 0);
}

int main(void) {
    test_the_code();
    test_sizes_it_does_not_cover();
    test_the_elements_share_the_set();
    test_where_a_message_may_be();
    test_when_it_is_sent();
    test_every_assignment();
    test_whose_it_is();
    test_other_addresses();
    test_under_noise();
    return check_report("5G's polar code, and how SIB1's control is laid out");
}
