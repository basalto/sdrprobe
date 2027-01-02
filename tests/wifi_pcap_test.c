#include "check.h"
#include "tech/wifi_pcap.h"
#include "wifi_air.h"

/*
 * The records, read back a field at a time as the formats say they lie: pcap's
 * own header, radiotap's (little-endian, each field on its own size), and then
 * the frame.
 */
static uint8_t out[WIFI_PCAP_RECORD_MAX];

static unsigned at16(int n) { return out[n] | (unsigned)out[n + 1] << 8; }
static uint32_t at32(int n) { return at16(n) | (uint32_t)at16(n + 2) << 16; }

static void test_what_a_file_begins_with(void) {
    check_size("its length", wifi_pcap_begin(out), 24);
    check_true("microseconds, this way round", at32(0) == 0xa1b2c3d4u);
    check_int("version 2", (int)at16(4), 2);
    check_int("point 4", (int)at16(6), 4);
    check_int("no record is longer", (long)at32(16), WIFI_PCAP_RECORD_MAX);
    check_int("radiotap before 802.11", (long)at32(20), 127);
}

static void test_a_beacon(void) {
    struct wifi_air a = wifi_air_make(11);
    struct wifi_octets f = wifi_beacon(1, "Invented", 11, 1);
    const struct wifi_log_entry *e;
    size_t length;

    wifi_air_send(&a, f);
    wifi_air_quiet(&a, 100000);
    check_int("heard", wifi_session_logged(a.session), 1);
    e = wifi_session_entry(a.session, 0);
    length = wifi_pcap_record(e, 1700000000.25, out);
    check_size("the record", length, (size_t)(16 + 23 + f.length - 4));
    check_int("its second", (long)at32(0), 1700000000);
    check_close("and the rest of it", at32(4), 250000, 1);
    check_int("this much kept", (long)at32(8), 23 + f.length - 4);
    check_int("which is all of it", (long)at32(12), 23 + f.length - 4);
    check_int("radiotap's version", out[16], 0);
    check_int("its length", (int)at16(18), 23);
    check_true("time, flags, rate, channel, level", at32(20) == 0x100fu);
    /* 2023-11-14 22:13:20.25, in microseconds. */
    check_true("the time again",
               ((uint64_t)at32(28) << 32 | at32(24)) / 10 ==
                   1700000000250000ull / 10);
    check_int("nothing at the end", out[32], 0);
    check_int("24 Mb/s in halves", out[33], 48);
    check_int("channel 11", (int)at16(34), 2462);
    check_int("2.4 GHz, and not 802.11b", (int)at16(36), 0x00c0);
    check_close("the level over -128 dBFS", out[38],
                e->level_dbfs + 128.0f, 0.51);
    check_true("and the frame", !memcmp(out + 39, f.at,
                                        (size_t)f.length - 4));
    wifi_session_free(a.session);
}

/* What a data frame carried is in no record. */
static void test_a_data_frame_is_its_header(void) {
    static const char secret[] = "what somebody typed, planted here";
    struct wifi_air a = wifi_air_make(6);
    struct wifi_octets f = wifi_data(1, 2, 9, secret, sizeof(secret));
    size_t length, n;
    int found = 0;

    wifi_air_send(&a, f);
    wifi_air_quiet(&a, 100000);
    length = wifi_pcap_record(wifi_session_entry(a.session, 0), 1.0, out);
    check_size("its header and no more", length, 16 + 23 + 26);
    check_int("with the length it had", (long)at32(12), 23 + f.length - 4);
    check_true("which is the frame's", !memcmp(out + 39, f.at, 26));
    for (n = 0; n + 8 <= sizeof(out); n++)
        found += !memcmp(out + n, secret, 8);
    check_int("nothing of what it carried", found, 0);
    wifi_session_free(a.session);
}

static void test_a_header_that_was_not_read(void) {
    struct wifi_log_entry e;

    memset(&e, 0, sizeof(e));
    e.format = WIFI_FORMAT_AX;
    e.channel = 6;
    check_size("is no record", wifi_pcap_record(&e, 1.0, out), 0);
}

int main(void) {
    test_what_a_file_begins_with();
    test_a_beacon();
    test_a_data_frame_is_its_header();
    test_a_header_that_was_not_read();
    return check_report("WiFi frames as pcap records, and what stays out");
}
