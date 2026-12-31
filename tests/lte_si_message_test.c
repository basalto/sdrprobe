/*
 * What a cell says about 5G in SIB2 and SIB24, where its messages come, and the
 * list of its blocks.
 *
 * The messages were written by another program's encoder (asn1tools) from
 * 36.331's own definitions, so a field this reader has wrong is not wrong in
 * both. Everything in them is invented.
 */
#include <string.h>

#include "check.h"
#include "model/si_list.h"
#include "tech/lte_si_message.h"

static uint8_t bits[1000];

static int bits_of(const char *hex) {
    int n = 0, k;

    for (; *hex; hex++)
        for (k = 3; k >= 0; k--)
            bits[n++] = (uint8_t)(((*hex <= '9' ? *hex - '0'
                                                : *hex - 'a' + 10) >> k) & 1);
    return n;
}

/* SIB2 with its optional parts, a TDD cell's sounding among them, and two
   operators of which the second offers 5G. Then SIB24 with two frequencies, the
   first with the timing of its blocks and a list of power limits. */
static const char full[] =
    "0083ed62c052c37af4b7d6000020003e79e9d88000c580c80a415a6c4828138eceb3870020"
    "01948a1b62a2c27258022689940120003e07e41c703004c89c14fd0007eea0";
static const char plain[] = "0000045eabf262afc37b7031000000ffe3a3f56785cf7128";
/* SIB3, which does not say how long it is, and SIB24 after it. */
static const char behind[] =
    "010003c4b30db450010f71311d8000ffe00df4100fde40081100200631402000";

static void test_what_it_reads(void) {
    struct lte_si_message m;
    int n = bits_of(full), i;

    check_int("read", lte_si_parse(bits, n, &m), 1);
    check_int("SIB2", m.has_sib2, 1);
    check_int("for two operators", m.sib2.count, 2);
    check_int("not the first", m.sib2.nr_offered[0], 0);
    check_int("the second", m.sib2.nr_offered[1], 1);
    check_int("SIB24", m.has_sib24, 1);
    check_int("two frequencies", m.sib24.count, 2);
    check_close("above 3 GHz", m.sib24.frequency[0].hz, 3620.64e6, 0.5);
    check_int("in band", m.sib24.frequency[0].band, 78);
    check_int("at", m.sib24.frequency[0].spacing_khz, 30);
    check_close("below", m.sib24.frequency[1].hz, 783.75e6, 0.5);
    check_int("in a band it does not say", m.sib24.frequency[1].band, 0);
    check_int("at", m.sib24.frequency[1].spacing_khz, 15);
    for (i = 0; i < n - 32; i++) {
        check_int("cut short it is no message", lte_si_parse(bits, i, &m), 0);
        check_int("and says nothing", m.has_sib2 + m.has_sib24, 0);
    }
}

static void test_the_first_release(void) {
    struct lte_si_message m;

    check_int("read", lte_si_parse(bits, bits_of(plain), &m), 1);
    check_int("SIB2", m.has_sib2, 1);
    check_int("without a word on 5G", m.sib2.count, 0);
    check_int("read as far as SIB3", lte_si_parse(bits, bits_of(behind), &m),
              1);
    check_int("SIB2 before it", m.has_sib2, 1);
    check_int("and not what is behind it", m.has_sib24, 0);

    bits_of(plain);
    bits[1] = 1;
    check_int("SIB1 is not one of these", lte_si_parse(bits, 192, &m), 0);
    check_int("nor is nothing", lte_si_parse(NULL, 0, &m), 0);
}

static void test_what_it_says_of_5g(void) {
    static const struct { enum lte_si_state state; const char *offer, *list; }
    cases[] = {
        { LTE_SI_UNASKED, "--", "--" },
        { LTE_SI_READING, "being read", "being read" },
        { LTE_SI_ABSENT, "SIB2 did not read", "the cell sends none" },
        { LTE_SI_UNLISTED, "SIB2 did not read",
          "whether it sends any did not read" },
        { LTE_SI_MISSED, "SIB2 did not read",
          "it sends them, and they were missed" }
    };
    struct lte_sib1_message who;
    struct lte_says_nr nr;
    char said[128], tight[12];
    size_t i;

    memset(&nr, 0, sizeof(nr));
    memset(&who, 0, sizeof(who));
    who.plmn_count = 2;
    strcpy(who.plmn[0].mcc, "001");
    strcpy(who.plmn[0].mnc, "01");
    strcpy(who.plmn[1].mcc, "999");
    strcpy(who.plmn[1].mnc, "002");
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        nr.offer_state = nr.list_state = cases[i].state;
        lte_nr_offer(&nr, &who, said, sizeof(said));
        check_str("of the operators", said, cases[i].offer);
        check_str("of the frequencies", lte_nr_no_list(&nr), cases[i].list);
        check_true("one word for a script",
                   !strchr(lte_si_state_name(cases[i].state), ' '));
    }

    nr.offer_state = nr.list_state = LTE_SI_READ;
    lte_nr_offer(&nr, &who, said, sizeof(said));
    check_str("no list is not a no", said, "not indicated");
    check_str("an empty SIB24", lte_nr_no_list(&nr), "SIB24 names no frequency");
    nr.sib24.count = 1;
    check_str("nothing to explain", lte_nr_no_list(&nr), "");
    nr.sib2.count = 2;
    nr.sib2.nr_offered[1] = 1;
    lte_nr_offer(&nr, &who, said, sizeof(said));
    check_str("each by name when they differ", said,
              "001-01 not indicated, 999-002 offered");
    lte_nr_offer(&nr, &who, tight, sizeof(tight));
    check_str("cut short and no further", tight, "001-01 not ");
    nr.sib2.nr_offered[0] = 1;
    lte_nr_offer(&nr, &who, said, sizeof(said));
    check_str("once when they agree", said, "offered");
}

/* 36.331 section 5.2.3: the windows follow one another, and subframe 5 of
   every other frame is SIB1's. */
static void test_the_windows(void) {
    struct si_schedule s = { 0 };
    uint8_t in[LTE_SI_SUBFRAMES];
    int message, n, wrong = 0;

    s.window = 20;
    for (message = 1; message <= 6; message++) {
        memset(in, 0, sizeof(in));
        lte_si_windows(&s, message, in);
        for (n = 0; n < LTE_SI_SUBFRAMES; n++)
            wrong += in[n] !=
                     (n / 20 == (message - 1) % 4 && n % 20 != 5);
    }
    check_int("one after another, and round again", wrong, 0);
}

static void test_what_blocks_hold(void) {
    int type;

    for (type = 1; type <= 33; type++)
        if (type != 22 && type != 23)
            check_true("every one listed has a line",
                       !strstr(lte_si_holds(type, 0), "does not know"));
    check_true("26a is not 26", strcmp(lte_si_holds(26, 'a'),
                                       lte_si_holds(26, 0)));
    check_true("no 22", strstr(lte_si_holds(22, 0), "does not know") != NULL);
    check_true("nor one past the end",
               strstr(lte_si_holds(99, 0), "does not know") != NULL);
    for (type = 1; type <= 14; type++)
        check_true("in 5G as well", !strstr(nr_si_holds(type), "does not know"));
    check_true("up to 14", strstr(nr_si_holds(15), "does not know") != NULL);
}

static void test_the_list(void) {
    static struct si_list list;
    struct si_schedule s = { 0 };
    int n;

    si_list_build(&s, 0, &list);
    check_int("SIB1 at least", list.count, 1);
    check_str("which was read", list.row[0].name, "SIB1");
    check_str("and no more", list.note,
              "Its list of the other blocks did not read.");
    s.read = 1;
    s.window = 20;
    si_list_build(&s, 0, &list);
    check_str("a cell with nothing else", list.note, "It lists no other block.");

    si_schedule_add(&s, 26, 'a', 3, 640, 0);
    si_schedule_add(&s, 0, 0, 4, 5120, 0);
    si_list_build(&s, 0, &list);
    check_int("three", list.count, 3);
    check_str("by name", list.row[1].name, "SIB26a");
    check_str("the message", list.row[1].message, "3");
    check_str("how often", list.row[1].every, "640 ms");
    check_str("sent", list.row[1].sent, "broadcast");
    check_str("one it does not know", list.row[2].name, "?");
    check_str("LTE sends all it lists", list.note,
              "Each message has 20 ms to come in. LTE has no blocks on "
              "demand.");
    si_list_build(&s, 1, &list);
    check_str("5G need not", list.note,
              "Each message has 20 slots to come in. None is on demand.");
    si_schedule_add(&s, 9, 0, 5, 80, 1);
    s.more = 1;
    si_list_build(&s, 1, &list);
    check_str("and says which", list.row[3].sent, "on demand");
    check_str("what to do about it", list.note,
              "Each message has 20 slots to come in. A phone has to ask for "
              "those on demand. SIB15 and later would be listed in a part that "
              "is not read here.");

    for (n = 0; n < 2 * SI_BLOCKS_MAX; n++)
        si_schedule_add(&s, 3, 0, 1, 80, 0);
    si_list_build(&s, 0, &list);
    check_int("no more than fit", list.count, SI_BLOCKS_MAX + 1);
    check_true("found by type", si_schedule_find(&s, 3) != NULL);
    check_true("and 26a is not SIB26", si_schedule_find(&s, 26) == NULL);
}

int main(void) {
    test_what_it_reads();
    test_the_first_release();
    test_what_it_says_of_5g();
    test_the_windows();
    test_what_blocks_hold();
    test_the_list();
    return check_report("LTE SIB2, SIB24 and the list of a cell's blocks");
}
