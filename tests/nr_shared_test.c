/*
 * 5G's low-density parity-check code, and the shared channel as it carries
 * SIB1: sizes, layout and coding, no samples.
 *
 * Both directions share the tables, so this cannot say they are 5G's. The
 * recording in check-nr-sib1 does.
 */
#include <math.h>
#include <string.h>

#include "check.h"
#include "tech/nr_ldpc.h"
#include "tech/nr_shared.h"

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

static void test_the_lift(void) {
    /* Worked from the rule by hand: columns of block, then the least lift. */
    static const struct { int bits, lift, set; } want[] = {
        { 40, 7, 3 },            /* 6 columns: 42 */
        { 192, 32, 0 },          /* 6: 192 exactly */
        { 193, 26, 6 },          /* 8: 208 */
        { 561, 64, 0 },          /* 9: 576 */
        { 641, 72, 4 },          /* 10: 720 */
        { 1048, 112, 3 },        /* the two on air */
        { 1144, 120, 7 },
        { 3840, 384, 1 },
    };
    struct nr_ldpc p;
    size_t n;

    for (n = 0; n < sizeof(want) / sizeof(want[0]); n++) {
        check_int("fits", nr_ldpc_make(&p, want[n].bits), 0);
        check_int("lift", p.lift, want[n].lift);
        check_int("set", p.set, want[n].set);
    }
    check_int("too long", nr_ldpc_make(&p, 3841), -1);
    check_int("nothing", nr_ldpc_make(&p, 0), -1);
}

/* Every lift there is, sent once round and more, from each of its places. */
static void test_the_code(void) {
    static float code[NR_LDPC_CODE_MAX], soft[NR_LDPC_CODE_MAX];
    static uint8_t block[NR_LDPC_BLOCK_MAX], got[NR_LDPC_BLOCK_MAX];
    static uint8_t sent[NR_LDPC_CODE_MAX];
    int sets = 0, bits, lift = 0, version = 0;

    seed = 3;
    for (bits = 7; bits <= NR_LDPC_BLOCK_MAX; bits += 1 + bits / 64) {
        struct nr_ldpc p;
        int count, k;

        nr_ldpc_make(&p, bits);
        if (p.lift == lift)
            continue;
        lift = p.lift;
        sets |= 1 << p.set;
        count = 50 * p.lift & ~1;
        for (k = 0; k < bits; k++)
            block[k] = noise() > 0.0f;
        nr_ldpc_encode(&p, block, version, sent, count);
        for (k = 0; k < count; k++)
            soft[k] = sent[k] ? -1.0f : 1.0f;
        memset(code, 0, sizeof(code));
        nr_ldpc_add(&p, soft, count, version, code);
        check_true("satisfies every check", nr_ldpc_decode(&p, code, got));
        check_true("and is what was sent", !memcmp(got, block, (size_t)bits));
        version = (version + 1) % 4;
    }
    check_int("all eight sets", sets, 255);
}

static struct nr_shared shared_for(int time, int blocks, int coding,
                                   int first_dmrs) {
    struct nr_assignment a = { 0 };
    struct nr_shared s;

    a.blocks = blocks;
    a.time_allocation = time;
    a.modulation_coding = coding;
    if (nr_shared_from(&a, first_dmrs, &s) < 0)
        memset(&s, 0, sizeof(s));
    return s;
}

static void test_where_and_how_much(void) {
    struct nr_shared s = shared_for(0, 30, 1, 2);
    struct nr_assignment a = { 0 };
    int time;

    /* The two on air. 12 symbols less 3, of 360 subcarriers. */
    check_int("begins", s.first_symbol, 2);
    check_int("lasts", s.symbols, 12);
    check_int("three reference symbols", s.dmrs_count, 3);
    check_int("the last", s.dmrs[2], 11);
    check_int("soft bits", s.soft_bits, 6480);
    check_int("message", s.bits, 1032);
    s = shared_for(1, 42, 1, 2);
    check_int("ends sooner", s.dmrs[2], 9);
    check_int("soft bits of 42 blocks", s.soft_bits, 7056);
    check_int("its message", s.bits, 1128);
    s = shared_for(0, 30, 1, 3);
    check_int("moves with the reference signal", s.first_symbol, 3);
    check_int("and ends where it did", s.symbols, 11);
    s = shared_for(13, 48, 0, 3);
    check_int("but for the shortest", s.first_symbol, 2);
    s = shared_for(3, 48, 0, 2);
    check_int("nine symbols in, one more", s.dmrs[1], 7);
    s = shared_for(4, 48, 0, 2);
    check_int("seven in, no more", s.dmrs_count, 1);

    for (time = 0; time < 16; time++) {
        int k;

        s = shared_for(time, 48, 9, 2);
        if (!s.symbols)
            continue;
        check_true("within the slot", s.first_symbol + s.symbols <= 14);
        for (k = 0; k < s.dmrs_count; k++)
            check_true("reference signals inside it",
                       s.dmrs[k] >= s.first_symbol &&
                           s.dmrs[k] < s.first_symbol + s.symbols);
        check_true("room for its bits", s.soft_bits <= NR_SHARED_SOFT_MAX &&
                                            s.bits <= NR_SHARED_BITS_MAX);
    }
    a.blocks = 30;
    a.interleaved = 1;
    check_int("scattered blocks", nr_shared_from(&a, 2, &s), -1);
    a.interleaved = 0;
    a.modulation_coding = 10;
    check_int("four bits to a symbol", nr_shared_from(&a, 2, &s), -1);
    a.modulation_coding = 0;
    a.time_allocation = 5;
    check_int("a short one", nr_shared_from(&a, 2, &s), -1);
    a.time_allocation = 0;
    a.blocks = 48;
    a.modulation_coding = 9;
    check_int("longer than it may be", nr_shared_from(&a, 2, &s), -1);
}

static void make_message(const struct nr_shared *s, uint8_t *message) {
    int k;

    for (k = 0; k < s->bits; k++)
        message[k] = noise() > 0.0f;
}

static void test_a_message(void) {
    static uint8_t message[NR_SHARED_BITS_MAX], got[NR_SHARED_BITS_MAX];
    static float soft[NR_SHARED_SOFT_MAX];
    int coding, version;

    seed = 5;
    for (coding = 0; coding < 9; coding++)
        for (version = 0; version < 4; version += 3) {
            struct nr_shared s = shared_for(0, 4 + 5 * coding, coding, 2);

            if (!s.bits)
                continue;
            /* The last place holds little of the block at a high rate. */
            s.version = coding < 6 ? version : 0;
            make_message(&s, message);
            nr_shared_encode(&s, 402, message, soft);
            check_int("reads", nr_shared_decode(&s, 402, soft, NULL, got), 1);
            check_true("what was sent",
                       !memcmp(got, message, (size_t)s.bits));
            check_int("not another cell's",
                      nr_shared_decode(&s, 403, soft, NULL, got), 0);
        }
}

/* Soft bits are in no unit: a recording at full scale has them past 1e12. */
static void test_how_loud(void) {
    static const float times[] = { 1e-9f, 1.0f, 1e14f };
    static uint8_t message[NR_SHARED_BITS_MAX], got[NR_SHARED_BITS_MAX];
    static float sent[NR_SHARED_SOFT_MAX], heard[NR_SHARED_SOFT_MAX];
    struct nr_shared s = shared_for(0, 30, 1, 2);
    int k, n;

    for (k = 0; k < 3; k++) {
        seed = 13;
        make_message(&s, message);
        nr_shared_encode(&s, 190, message, sent);
        for (n = 0; n < s.soft_bits; n++)
            heard[n] = times[k] * (0.708f * sent[n] + noise());   /* -3 dB */
        check_int("reads at any level",
                  nr_shared_decode(&s, 190, heard, NULL, got), 1);
    }
}

/* A cell sends SIB1 as versions 0, 2, 3 and 1, over and over. At this level
   one alone does not read. */
static void test_adding_repeats(void) {
    static const int order[4] = { 0, 2, 3, 1 };
    static uint8_t message[NR_SHARED_BITS_MAX], got[NR_SHARED_BITS_MAX];
    static float sent[NR_SHARED_SOFT_MAX], heard[NR_SHARED_SOFT_MAX];
    static struct nr_shared_sum sum;
    struct nr_shared s = shared_for(1, 13, 8, 3);
    int round, k, n, alone = 0, added = 0, wrong = 0;

    check_int("as cell 981 sends it", s.bits, 1128);
    seed = 21;
    make_message(&s, message);
    for (round = 0; round < 20; round++) {
        int read = 0;

        memset(&sum, 0, sizeof(sum));
        for (k = 0; k < 4; k++) {
            s.version = order[k];
            nr_shared_encode(&s, 981, message, sent);
            for (n = 0; n < s.soft_bits; n++)
                heard[n] = 0.708f * sent[n] + noise();       /* -3 dB */
            alone += nr_shared_decode(&s, 981, heard, NULL, got);
            if (nr_shared_decode(&s, 981, heard, &sum, got)) {
                read = 1;
                wrong += memcmp(got, message, (size_t)s.bits) != 0;
            }
        }
        added += read;
    }
    check_int("none alone", alone, 0);
    check_int("every four together", added, 20);
    check_int("and as sent", wrong, 0);

    /* What another cell said is no help, and is not kept. */
    s.version = 0;
    nr_shared_encode(&s, 703, message, sent);
    check_int("reads alone", nr_shared_decode(&s, 703, sent, &sum, got), 1);
    check_int("and adds nothing", sum.pci, 981);
    for (n = 0; n < s.soft_bits; n++)
        heard[n] = noise();
    nr_shared_decode(&s, 703, heard, &sum, got);
    check_int("starts over", sum.count, 1);
}

/* By hand over 200 of each: all read at -4 dB, 59 at -5 and none at -6. */
static void test_under_noise(void) {
    static uint8_t message[NR_SHARED_BITS_MAX], got[NR_SHARED_BITS_MAX];
    static float sent[NR_SHARED_SOFT_MAX], heard[NR_SHARED_SOFT_MAX];
    struct nr_shared s = shared_for(0, 30, 1, 2);
    int k, n, read = 0, wrong = 0, chance = 0;

    seed = 11;
    make_message(&s, message);
    nr_shared_encode(&s, 190, message, sent);
    for (k = 0; k < 40; k++) {
        for (n = 0; n < s.soft_bits; n++)
            heard[n] = 0.631f * sent[n] + noise();   /* -4 dB */
        if (!nr_shared_decode(&s, 190, heard, NULL, got))
            continue;
        read++;
        wrong += memcmp(got, message, (size_t)s.bits) != 0;
    }
    check_msg(read >= 38, "%d of 40\n", read);
    check_int("none of them wrong", wrong, 0);
    for (k = 0; k < 40; k++) {
        for (n = 0; n < s.soft_bits; n++)
            heard[n] = noise();
        chance += nr_shared_decode(&s, k, heard, NULL, got);
    }
    check_int("nothing in noise", chance, 0);
    memset(heard, 0, sizeof(heard));
    check_int("nor in silence", nr_shared_decode(&s, 190, heard, NULL, got), 0);
}

int main(void) {
    test_the_lift();
    test_the_code();
    test_where_and_how_much();
    test_a_message();
    test_how_loud();
    test_adding_repeats();
    test_under_noise();
    return check_report(
        "5G's shared channel: its code, and where SIB1 is in it");
}
