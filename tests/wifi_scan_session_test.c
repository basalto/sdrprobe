#include <string.h>

#include "check.h"
#include "tech/wifi_phy.h"
#include "tech/wifi_scan_session.h"

#define STAY ((uint64_t)(WIFI_SCAN_STAY_SECONDS * WIFI_RATE_HZ))

static void begin(struct wifi_scan_session *s, int count) {
    int channels[WIFI_CHANNELS_MAX], n;

    for (n = 0; n < wifi_channel_count(); n++)
        channels[n] = wifi_channel_at(n);
    check_int("it starts", wifi_scan_start(s, channels, count), 0);
}

static void test_a_walk(void) {
    struct wifi_scan_session s;
    double now = 10.0;
    int n;

    begin(&s, 13);
    for (n = 1; n <= 13; n++) {
        check_int("the next channel", wifi_scan_wants(&s), n);
        wifi_scan_arrived(&s, now);
        check_int("and there it stays", wifi_scan_wants(&s), 0);
        /* Slowly: what counts is what was heard. */
        wifi_scan_heard(&s, STAY / 2, now += 2.0);
        check_int("until enough was heard", wifi_scan_wants(&s), 0);
        wifi_scan_heard(&s, 0, now += 2.0);
        wifi_scan_heard(&s, STAY / 2, now += 0.5);
    }
    check_true("it is over", !wifi_scan_on(&s));
    check_int("with all of them heard", s.done, 13);
    check_true("and nothing wrong", !s.problem[0] && !s.stopped);
    check_int("it wants nothing", wifi_scan_wants(&s), 0);
}

static void test_a_refusal(void) {
    struct wifi_scan_session s;

    begin(&s, 13);
    wifi_scan_arrived(&s, 0.0);
    wifi_scan_heard(&s, STAY, 1.0);
    wifi_scan_refused(&s, "it would not go");
    check_true("it is over", !wifi_scan_on(&s));
    check_str("and says why", s.problem, "it would not go");
    check_int("one was heard", s.done, 1);
    wifi_scan_arrived(&s, 2.0);
    check_true("and stays over", !wifi_scan_on(&s));
}

static void test_a_stop_and_a_silence(void) {
    struct wifi_scan_session s;

    begin(&s, 3);
    wifi_scan_arrived(&s, 0.0);
    wifi_scan_end(&s);
    check_true("stopped", s.stopped && !wifi_scan_on(&s) && !s.problem[0]);

    begin(&s, 3);
    wifi_scan_arrived(&s, 100.0);
    wifi_scan_heard(&s, 0, 102.9);
    check_true("it waits a while", wifi_scan_on(&s));
    wifi_scan_heard(&s, 0, 103.1);
    check_true("and not for ever", !wifi_scan_on(&s));
    check_true("naming the channel", strstr(s.problem, "channel 1") != NULL);
    check_int("nowhere to go is no walk", wifi_scan_start(&s, NULL, 0), -1);
}

int main(void) {
    test_a_walk();
    test_a_refusal();
    test_a_stop_and_a_silence();
    return check_report("the walk along the WiFi channels");
}
