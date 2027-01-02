#include <stdint.h>
#include <string.h>

#include "check.h"
#include "tech/wifi_frame.h"
#include "wifi_annex.h"
#include "wifi_frames.h"

static struct wifi_frame frame;

static int reads(const struct wifi_octets *f) {
    return wifi_frame_read(f->at, f->length, &frame) == 0;
}

/* The annex's printed check is a known mistake, and 67 33 21 b6 is what later
   editions print. Its header is not a good example of one: its octets name a
   control frame that does not exist. */
static void test_the_standards_own_message(void) {
    uint8_t octets[100];
    char text[18];

    memcpy(octets, wifi_annex_message, 100);
    check_int("the printed check does not pass",
              wifi_frame_read(octets, 100, &frame), -1);
    memcpy(octets + 96, "\x67\x33\x21\xb6", 4);
    check_int("and the corrected one does", wifi_frame_read(octets, 100, &frame),
              0);
    wifi_address_text(frame.address[0], text);
    check_str("to", text, "00:60:08:cd:37:a6");
}

static void test_a_beacon(void) {
    struct wifi_octets f = wifi_opening(0x80, 7, 2748, 1);
    uint8_t country[6] = { 'X', 'Z', ' ', 1, 13, 20 }, on = 11;
    uint8_t load[5] = { 4, 1, 51, 0, 0 }, rates[3] = { 0x82, 0x8c, 0xff };
    uint8_t ht[22] = { 11, 7 };

    wifi_put_element(&f, 0, "Invented", 8);
    wifi_put_element(&f, 1, rates, 3);
    wifi_put_element(&f, 3, &on, 1);
    wifi_put_element(&f, 7, country, 6);
    wifi_put_element(&f, 11, load, 5);
    wifi_put_rsn(&f, 2, 8);
    wifi_put_element(&f, 61, ht, 22);
    wifi_close(&f);
    check_true("it reads", reads(&f));
    check_int("a beacon", frame.kind, WIFI_KIND_BEACON);
    check_int("its sequence number", frame.sequence, 2748);
    check_true("with details", frame.has_details);
    check_int("the name's length", frame.details.name_length, 8);
    check_true("the name", !memcmp(frame.details.name, "Invented", 8));
    check_int("not hidden", frame.details.hidden, 0);
    check_int("its channel", frame.details.channel, 11);
    check_int("its width", frame.details.width_mhz, 40);
    check_int("its interval", frame.details.interval, 100);
    check_str("its country", frame.details.country, "XZ");
    check_int("its stations", frame.details.stations, 260);
    check_int("its load", frame.details.load_percent, 20);
    check_str("its security", wifi_security_name(frame.details.security),
              "WPA2/WPA3");
    check_int("its slowest rate", frame.details.slowest_kbps, 1000);
    check_int("its fastest, and not a demand", frame.details.fastest_kbps, 6000);
    check_int("a beacon is kept but for its check",
              wifi_frame_kept(&frame, f.length), f.length - 4);
}

static enum wifi_security guarded(int private, int management, int another,
                                  int wpa) {
    static const uint8_t old[22] = { 0, 0x50, 0xf2, 1, 1, 0, 0, 0x50, 0xf2, 2,
                                     1, 0, 0, 0x50, 0xf2, 2,
                                     1, 0, 0, 0x50, 0xf2, 2 };
    struct wifi_octets f = wifi_opening(0x50, 1, 1, private);

    if (wpa)
        wifi_put_element(&f, 221, old, 22);
    if (management)
        wifi_put_rsn(&f, management, another);
    wifi_close(&f);
    return reads(&f) ? frame.details.security : WIFI_SECURITY_UNKNOWN;
}

static void test_security(void) {
    check_int("open", guarded(0, 0, 0, 0), WIFI_SECURITY_OPEN);
    check_int("WEP", guarded(1, 0, 0, 0), WIFI_SECURITY_WEP);
    check_int("WPA", guarded(1, 0, 0, 1), WIFI_SECURITY_WPA);
    check_int("WPA2, and WPA beside it", guarded(1, 2, 0, 1),
              WIFI_SECURITY_WPA2);
    check_int("WPA3", guarded(1, 8, 0, 0), WIFI_SECURITY_WPA3);
    check_int("WPA2 by a hash of 256", guarded(1, 6, 0, 0), WIFI_SECURITY_WPA2);
    check_int("enterprise", guarded(1, 1, 5, 0), WIFI_SECURITY_ENTERPRISE);
    check_int("OWE", guarded(1, 18, 0, 0), WIFI_SECURITY_OWE);
    check_int("one nobody knows", guarded(1, 30, 0, 0), WIFI_SECURITY_UNKNOWN);
}

/* Lengths past the end of an element, and of the frame. */
static void test_lengths_from_somebody_else(void) {
    struct wifi_octets f = wifi_opening(0x80, 1, 1, 1);
    uint8_t rsn[8] = { 1, 0, 0, 0x0f, 0xac, 4, 0xff, 0xff };
    uint8_t lies[3] = { 0, 200, 'x' };
    int cut, k, n;

    wifi_put_element(&f, 48, rsn, 8);
    wifi_put(&f, lies, 3);
    wifi_close(&f);
    check_true("a name said to be longer than the frame", reads(&f));
    check_int("is not read", frame.details.name_length, 0);
    check_int("nor is a list of suites",  frame.details.security,
              WIFI_SECURITY_UNKNOWN);

    f = wifi_opening(0x80, 1, 1, 0);
    {
        uint8_t long_name[40];

        memset(long_name, 'n', 40);
        wifi_put_element(&f, 0, long_name, 40);
    }
    wifi_close(&f);
    check_true("a name of 40", reads(&f));
    check_int("is longer than a name can be", frame.details.name_length, 0);

    /* Every cut of a beacon, closed again so that its check passes, and then
       every element's length spoilt. */
    for (cut = 0; cut < wifi_beacon(1, "Invented", 6, 1).length - 4; cut++) {
        f = wifi_beacon(1, "Invented", 6, 1);
        f.length = cut;
        wifi_close(&f);
        if (reads(&f))
            check_msg(wifi_frame_kept(&frame, f.length) <= cut,
                      "cut at %d, kept %d\n", cut,
                      wifi_frame_kept(&frame, f.length));
    }
    for (k = 36; k < wifi_beacon(1, "Invented", 6, 1).length - 4; k++)
        for (n = 0; n < 256; n += 15) {
            f = wifi_beacon(1, "Invented", 6, 1);
            f.length -= 4;
            f.at[k] = (uint8_t)n;
            wifi_close(&f);
            check_true("a spoilt octet is survived", reads(&f));
        }
}

static void test_a_bad_check(void) {
    struct wifi_octets f = wifi_beacon(1, "Invented", 6, 1);
    int bit;

    for (bit = 0; bit < f.length * 8; bit += 37) {
        f.at[bit / 8] ^= (uint8_t)(1 << bit % 8);
        check_true("one bit wrong and nothing is read", !reads(&f));
        check_int("nor is an address left in it", frame.address_count, 0);
        f.at[bit / 8] ^= (uint8_t)(1 << bit % 8);
    }
}

static void test_a_hidden_name(void) {
    struct wifi_octets f = wifi_opening(0x80, 1, 1, 1);
    static const uint8_t none[9];

    wifi_put_element(&f, 0, none, 9);
    wifi_close(&f);
    check_true("zeros for a name", reads(&f) && frame.details.hidden);
    f = wifi_beacon(1, "", 1, 1);
    check_true("and none at all", reads(&f) && frame.details.hidden);
}

static void test_who_is_who(void) {
    struct wifi_octets f = wifi_data(1, 9, 77, "secret", 6);
    uint8_t cts[4] = { 0xc4, 0, 10, 0 }, rts[4] = { 0xb4, 0, 10, 0 };

    check_true("data to an access point", reads(&f));
    check_int("is to the first address", frame.to, 0);
    check_int("from the second", frame.from, 1);
    check_int("in the network of the first", frame.network, 0);
    check_int("its priority", frame.priority, 5);
    check_int("its contents are protected", frame.protected_contents, 1);
    check_int("its header is all that is kept",
              wifi_frame_kept(&frame, f.length), 26);

    f = wifi_ack(3);
    check_true("an acknowledgement", reads(&f));
    check_int("says whom it is for", frame.to, 0);
    check_int("and not who sends it", frame.from, -1);
    check_int("and has one address", frame.address_count, 1);

    memset(&f, 0, sizeof(f));
    wifi_put(&f, cts, 4);
    wifi_put_address(&f, 2, 1);
    wifi_close(&f);
    check_true("nor does a CTS", reads(&f) && frame.from == -1);
    memset(&f, 0, sizeof(f));
    wifi_put(&f, rts, 4);
    wifi_put_address(&f, 1, 1);
    wifi_put_address(&f, 2, 1);
    wifi_close(&f);
    check_true("an RTS does", reads(&f) && frame.from == 1);

    f = wifi_data(1, 9, 77, "twelve of it", 12);
    f.length -= 4;
    f.at[1] |= 3;            /* between access points, so a fourth address */
    wifi_close(&f);
    check_true("four addresses", reads(&f) && frame.address_count == 4);
    check_int("are in no one network", frame.network, -1);
    check_int("and six octets more of header", frame.header_length, 32);

    f = wifi_asking(4, "Invented", 2);
    check_true("a device asking for a network", reads(&f) && frame.asks_name);
    check_true("by name", frame.asked_length == 8 &&
                              !memcmp(frame.asked, "Invented", 8));
    f = wifi_asking(4, "", 2);
    check_true("and for any", reads(&f) && !frame.asks_name);
}

static void expect_name(const char *what, const char *from, int length,
                        const char *to) {
    char text[WIFI_NAME_TEXT_MAX];

    wifi_name_text((const uint8_t *)from, length, text, sizeof(text));
    check_str(what, text, to);
}

static void test_a_name_as_text(void) {
    char most[32], text[WIFI_NAME_TEXT_MAX];
    int n;

    expect_name("plain", "Casa 2", 6, "Casa 2");
    expect_name("markup is text", "<b>&\"'", 6, "<b>&\"'");
    expect_name("accents", "Caf\xc3\xa9", 5, "Caf\xc3\xa9");
    expect_name("a control", "a\nb\x01", 4, "a\\x0a" "b\\x01");
    expect_name("a cut character", "ab\xc3", 3, "ab\\xc3");
    expect_name("a character longer than it need be", "\xc0\xaf", 2,
                "\\xc0\\xaf");
    expect_name("half of a pair", "\xed\xa0\x80", 3, "\\xed\\xa0\\x80");
    expect_name("text turned round", "\xe2\x80\xae" "a", 4,
                "\\xe2\\x80\\xae" "a");
    expect_name("a name that looks like one of these", "\\x41", 4, "\\x5cx41");
    for (n = 0; n < 32; n++)
        most[n] = (char)(0x80 + n);
    wifi_name_text((const uint8_t *)most, 32, text, sizeof(text));
    check_int("the longest fits", (long)strlen(text), 128);
    wifi_name_text((const uint8_t *)"Caf\xc3\xa9", 5, text, 5);
    check_str("and a short buffer ends between characters", text, "Caf");
}

int main(void) {
    test_the_standards_own_message();
    test_a_beacon();
    test_security();
    test_lengths_from_somebody_else();
    test_a_bad_check();
    test_a_hidden_name();
    test_who_is_who();
    test_a_name_as_text();
    return check_report("what a WiFi frame says, and how long it is trusted");
}
