#include "check.h"

#include "tech/lte_sib1_message.h"

/*
 * Messages written out by hand from 36.331's definition, a field to a string,
 * so that no encoder shares a mistake with the reader. The networks are 001
 * and 999, which are set aside for tests, and the numbers are invented.
 */

#define MAX_BITS 512

static int bits_of(const char *const *fields, uint8_t *out) {
    int n = 0;
    for (; *fields; fields++) {
        const char *c;
        for (c = *fields; *c; c++)
            if (*c == '0' || *c == '1')
                out[n++] = (uint8_t)(*c - '0');
    }
    return n;
}

static const char *const plain[] = {
    "0", "1",                                   /* c1, this block */
    "0", "0", "0",                              /* no p-Max, TDD, extension */
    "0",                                        /* no group identity */
    "000",                                      /* one network */
    "1", "0000 0000 0001", "0", "0000 0001",    /* 001, two digits: 01 */
    "1",                                        /* not reserved */
    "0001 0010 0011 0100",                      /* area 0x1234 */
    "0000 1010 1011 1100 1101 1110 1111",       /* cell 0x0abcdef */
    "1", "0", "0",                              /* not barred, allowed, open */
    "0", "000101",                              /* -65, no offset */
    "010011",                                   /* band 20 */
    "00000", "000", "00000",                    /* one SI message, no more */
    "010", "00111", "000",                      /* window, tag, padding */
    NULL
};

static void test_one_network(void) {
    uint8_t bits[MAX_BITS];
    struct lte_sib1_message m;
    int n = bits_of(plain, bits);

    check_int("read", lte_sib1_parse(bits, n, &m), 1);
    check_int("networks", m.plmn_count, 1);
    check_str("country", m.plmn[0].mcc, "001");
    check_str("network", m.plmn[0].mnc, "01");
    check_int("reserved", m.plmn[0].reserved, 0);
    check_int("tracking area", m.tracking_area, 0x1234);
    check_int("cell identity", (long)m.cell_identity, 0x0abcdef);
    check_int("barred", m.barred, 0);
    check_int("band", m.band, 20);
}

/* Everything optional present, and as many networks as there may be. */
static const char *const crowded[] = {
    "0", "1",
    "1", "0", "1",                              /* p-Max, and an extension */
    "1",                                        /* a group identity */
    "101",                                      /* six networks */
    "1", "0000 0000 0001", "0", "0000 0001", "1",       /* 001 01 */
    "0",                   "0", "0000 0010", "0",       /* 001 02 reserved */
    "0",                   "1", "0000 0000 0011", "1",  /* 001 003 */
    "1", "1001 1001 1001", "0", "0111 0000", "1",       /* 999 70 */
    "0",                   "1", "0111 0000 0001", "1",  /* 999 701 */
    "0",                   "0", "1001 1001", "1",       /* 999 99 */
    "1111 1111 1111 1110",
    "1111 1111 1111 1111 1111 1111 1110",
    "0", "1", "1",                              /* barred, closed */
    "101 0101 0101 0101 0101 0101 0101",        /* the group, 27 bits */
    "1", "110000", "111",                       /* -22, with an offset */
    "111111",                                   /* p-Max */
    "111111",                                   /* band 64 */
    NULL
};

static void test_everything_at_once(void) {
    static const char *const names[6][2] = {
        {"001", "01"}, {"001", "02"}, {"001", "003"},
        {"999", "70"}, {"999", "701"}, {"999", "99"}
    };
    uint8_t bits[MAX_BITS];
    struct lte_sib1_message m;
    int n = bits_of(crowded, bits), i;

    check_int("read", lte_sib1_parse(bits, n, &m), 1);
    check_int("networks", m.plmn_count, 6);
    for (i = 0; i < 6; i++) {
        check_str("country, given or carried on", m.plmn[i].mcc, names[i][0]);
        check_str("network", m.plmn[i].mnc, names[i][1]);
        check_int("reserved", m.plmn[i].reserved, i == 1);
    }
    check_int("tracking area", m.tracking_area, 0xfffe);
    check_int("cell identity", (long)m.cell_identity, 0xffffffe);
    check_int("barred", m.barred, 1);
    check_int("band", m.band, 64);

    /* The band is the last thing read, so any less is not the message. */
    for (i = 0; i < n; i++)
        check_int("a message cut short", lte_sib1_parse(bits, i, &m), 0);
}

static void refuse(const char *what, int at, const char *replacement) {
    uint8_t bits[MAX_BITS];
    struct lte_sib1_message m;
    int n = bits_of(plain, bits);

    while (*replacement)
        bits[at++] = (uint8_t)(*replacement++ - '0');
    check_int(what, lte_sib1_parse(bits, n, &m), 0);
}

static void test_what_is_refused(void) {
    refuse("an undefined kind of message", 0, "1");
    refuse("another system information message", 1, "0");
    refuse("seven networks", 6, "110");
    refuse("a first network with no country", 9, "0");
    refuse("a digit past nine in the country", 10, "1010");
    refuse("a digit past nine in the network", 23, "1111");
    refuse("a level outside its range", 80, "110001");
}

static void test_operators_as_text(void) {
    struct lte_sib1_message m;
    char text[64], tight[8];

    memset(&m, 0, sizeof(m));
    m.plmn_count = 2;
    strcpy(m.plmn[0].mcc, "001");
    strcpy(m.plmn[0].mnc, "01");
    strcpy(m.plmn[1].mcc, "001");
    strcpy(m.plmn[1].mnc, "002");
    m.plmn[1].reserved = 1;
    lte_sib1_operators(&m, "MCC ", " MNC ", text, sizeof(text));
    check_str("every operator", text,
              "MCC 001 MNC 01, MCC 001 MNC 002 (reserved)");
    lte_sib1_operators(&m, "", " / ", tight, sizeof(tight));
    check_str("cut short and no further", tight, "001 / 0");
}

int main(void) {
    test_operators_as_text();
    test_one_network();
    test_everything_at_once();
    test_what_is_refused();
    return check_report("LTE SIB1: whose cell it says it is");
}
