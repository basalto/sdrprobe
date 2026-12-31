/*
 * 5G's System Information Block 1 read out of bits written here by hand, field
 * by field. No number in it is a cell's: the areas and identities are made up.
 */
#include <string.h>

#include "check.h"
#include "tech/nr_sib1_message.h"

static uint8_t bits[2000];
static int used;

static void put(int count, uint64_t value) {
    while (count--)
        bits[used++] = (uint8_t)((value >> count) & 1);
}

static void digits(const char *text) {
    for (; *text; text++)
        put(4, (uint64_t)(*text - '0'));
}

/* Which message, and what is in it: selection, failure, schedule, serving. */
static void begin(int selection, int failure, int schedule, int serving) {
    used = 0;
    put(2, 1);
    put(1, (uint64_t)selection);
    put(1, (uint64_t)failure);
    put(1, (uint64_t)schedule);
    put(1, (uint64_t)serving);
    put(7, 0x55);
}

static void operator_of(const char *mcc, const char *mnc) {
    put(1, mcc != NULL);
    if (mcc)
        digits(mcc);
    put(1, strlen(mnc) == 3);
    digits(mnc);
}

static void serving(int band) {
    put(5, 0x0f);
    put(1, 0);
    put(3, 0);
    put(2, 2);
    put(10, (uint64_t)(band - 1));
    put(12, 0);
}

static void test_the_usual_one(void) {
    struct nr_sib1_message m;
    int whole;

    begin(1, 1, 1, 1);
    put(4, 2);                          /* quality, and no other option */
    put(6, 6);
    put(5, 21);
    put(1, 0);
    put(1, 0);
    put(4, 0);                          /* one entry */
    put(3, 2);                          /* with an area */
    put(4, 0);                          /* of one operator */
    operator_of("268", "03");
    put(24, 0xabcdef);
    put(36, 0x923456789ull);
    put(1, 1);
    whole = used;
    put(1, 1);                          /* failure control, with an offset */
    put(9, 0x1ff);
    put(4, 0);                          /* a schedule */
    put(5, 1);
    put(1, 0);                          /* one message of two blocks */
    put(3, 1);
    put(5, 1);
    put(2, 2);
    put(1, 0);
    put(4, 0);
    put(5, 31);
    put(2, 0);
    put(1, 1);                          /* the second of a later kind */
    put(7, 3);
    put(1, 1);                          /* another message, of one */
    put(3, 6);
    put(5, 0);
    put(2, 1);
    put(5, 9);
    put(4, 10);                         /* the longest window */
    serving(78);

    check_int("reads", nr_sib1_parse(bits, used, &m), 1);
    check_int("one operator", m.plmn_count, 1);
    check_str("country", m.plmn[0].mcc, "268");
    check_str("network", m.plmn[0].mnc, "03");
    check_int("area", m.plmn[0].tracking_area, 0xabcdef);
    check_true("identity", m.plmn[0].cell_identity == 0x923456789ull);
    check_int("open to all", m.plmn[0].reserved, 0);
    check_int("band", m.band, 78);
    check_int("the list", m.schedule.read, 1);
    check_int("two messages", m.schedule.messages, 2);
    check_int("three blocks", m.schedule.count, 3);
    check_int("the first", m.schedule.block[0].type, 2);
    check_int("of a later kind", m.schedule.block[1].type, 0);
    check_int("how often", m.schedule.block[1].period_ms, 160);
    check_int("sent", m.schedule.block[1].on_demand, 0);
    check_int("the other message's", m.schedule.block[2].type, 11);
    check_int("seldom", m.schedule.block[2].period_ms, 5120);
    check_int("and only when asked for", m.schedule.block[2].on_demand, 1);
    check_int("window", m.schedule.window, 5120);

    check_int("without the rest", nr_sib1_parse(bits, whole, &m), 1);
    check_int("no band", m.band, 0);
    check_int("cut in the identity", nr_sib1_parse(bits, whole - 2, &m), 0);
}

/* Two entries, the first shared by two operators of one country. */
static void test_a_shared_cell(void) {
    struct nr_sib1_message m;

    begin(0, 0, 0, 1);
    put(1, 1);                          /* extended */
    put(1, 1);                          /* and closed to other uses */
    put(4, 1);
    put(3, 3);                          /* area and a smaller one */
    put(4, 1);
    operator_of("001", "01");
    operator_of(NULL, "002");
    put(24, 7);
    put(8, 200);
    put(36, 5);
    put(1, 0);
    put(3, 4);                          /* extended itself, and no area */
    put(4, 0);
    operator_of("999", "99");
    put(36, 6);
    put(1, 1);
    put(1, 0);                          /* its two extensions, one there */
    put(6, 1);
    put(2, 1);
    put(8, 2);
    put(16, 0xffff);
    put(1, 0);                          /* and the outer one */
    put(6, 0);
    put(1, 1);
    put(8, 1);
    put(8, 0xff);
    serving(28);

    check_int("reads", nr_sib1_parse(bits, used, &m), 1);
    check_int("three operators", m.plmn_count, 3);
    check_str("the country before it", m.plmn[1].mcc, "001");
    check_str("three digits", m.plmn[1].mnc, "002");
    check_int("the same area", m.plmn[1].tracking_area, 7);
    check_int("kept for the operator", m.plmn[1].reserved, 1);
    check_int("none given", m.plmn[2].tracking_area, -1);
    check_true("its own identity", m.plmn[2].cell_identity == 6);
    check_int("not kept", m.plmn[2].reserved, 0);
    check_int("band", m.band, 28);
}

static void test_what_it_refuses(void) {
    struct nr_sib1_message m;
    int n;

    begin(0, 0, 0, 0);
    bits[1] = 0;
    check_int("another message", nr_sib1_parse(bits, used, &m), 0);
    begin(0, 0, 0, 0);
    put(6, 0);
    put(3, 0);
    put(4, 0);
    operator_of(NULL, "01");
    put(60, 0);
    check_int("no country at all", nr_sib1_parse(bits, used, &m), 0);
    begin(0, 0, 0, 0);
    put(6, 0);
    put(3, 0);
    put(4, 0);
    put(1, 1);
    put(12, 0xa00);
    put(60, 0);
    check_int("a digit past nine", nr_sib1_parse(bits, used, &m), 0);
    begin(0, 0, 0, 0);
    put(6, 15);
    for (n = 0; n < 4; n++)
        put(50, 0);
    check_int("too many entries", nr_sib1_parse(bits, used, &m), 0);
    check_int("nothing", nr_sib1_parse(bits, 0, &m), 0);
    memset(bits, 1, sizeof(bits));
    for (n = 0; n < (int)sizeof(bits); n += 7)
        check_int("all ones", nr_sib1_parse(bits, n, &m), 0);
}

int main(void) {
    test_the_usual_one();
    test_a_shared_cell();
    test_what_it_refuses();
    return check_report("whose cell 5G's SIB1 says it is");
}
