#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "tech/wifi_channel.h"
#include "tech/wifi_session.h"
#include "wifi_frames.h"
#include "wifi_tx.h"

/*
 * Frames through the whole chain and into the session, one after another with
 * a little quiet between them, as if the air were that orderly.
 */
struct air {
    struct wifi_session *session;
    uint64_t at;
    double level;
};

static uint32_t seed = 5;
static float ai[400000], aq[400000];

static struct air air_make(int channel) {
    struct air a = { wifi_session_make(), 40000, 1.0 };

    wifi_session_tuned(a.session, channel, 1.0f);
    return a;
}

static void quiet(struct air *a, size_t pairs) {
    size_t n;

    for (n = 0; n < pairs; n++) {
        ai[n] = (float)(0.0005 * wifi_tx_normal(&seed));
        aq[n] = (float)(0.0005 * wifi_tx_normal(&seed));
    }
    wifi_session_feed(a->session, ai, aq, pairs, a->at, (double)a->at / 20e6);
    a->at += pairs;
}

/* `rate` is the index of a rate, 4 being 24 Mb/s. */
static void send_tx(struct air *a, struct wifi_tx *tx) {
    struct wifi_tx_path path = { .snr_db = 200, .offset_hz = 12e3 };
    size_t pairs = wifi_tx_pairs(tx), n, all = pairs + 2000;

    memset(ai, 0, all * sizeof(*ai));
    memset(aq, 0, all * sizeof(*aq));
    wifi_tx_send(tx, &path, ai + 400, aq + 400, pairs + 40, 20);
    free(tx);
    for (n = 0; n < all; n++) {
        ai[n] = (float)(a->level * ai[n] + 0.0005 * wifi_tx_normal(&seed));
        aq[n] = (float)(a->level * aq[n] + 0.0005 * wifi_tx_normal(&seed));
    }
    wifi_session_feed(a->session, ai, aq, all, a->at, (double)a->at / 20e6);
    a->at += all;
}

static void send(struct air *a, struct wifi_octets f) {
    send_tx(a, wifi_tx_frame(4, f.at, f.length, 33));
}

static const uint8_t *address(int group, int n) {
    static uint8_t a[6];

    memset(a, 0, sizeof(a));
    a[0] = 2;
    a[3] = 0;
    a[4] = (uint8_t)group;
    a[5] = (uint8_t)n;
    return a;
}

static const struct wifi_known_device *device(const struct air *a, int n) {
    int k;

    for (k = 0; k < wifi_session_devices(a->session); k++)
        if (!memcmp(wifi_session_device(a->session, k)->address, address(2, n),
                    6))
            return wifi_session_device(a->session, k);
    return NULL;
}

static void test_a_network_and_its_devices(void) {
    struct air a = air_make(6);
    const struct wifi_known_network *net;
    const struct wifi_known_device *d;
    const struct wifi_log_entry *e;

    send(&a, wifi_beacon(1, "Invented", 6, 1));
    a.level = 0.1;
    send(&a, wifi_data(1, 2, 9, "contents", 8));
    a.level = 1.0;
    send(&a, wifi_ack(2));
    send(&a, wifi_asking(3, "Elsewhere", 1));
    send(&a, wifi_asking(3, "Elsewhere", 2));
    send(&a, wifi_asking(3, "Somewhere", 3));
    quiet(&a, 200000);

    check_int("one network", wifi_session_networks(a.session), 1);
    net = wifi_session_find(a.session, address(1, 1));
    check_true("found by its address", net != NULL);
    if (net) {
        check_true("described", net->described);
        check_int("its name's length", net->says.name_length, 8);
        check_true("its name", !memcmp(net->says.name, "Invented", 8));
        check_int("it sent one frame", (long)net->frames, 1);
        check_int("heard on", net->heard_on, 6);
    }
    check_int("two devices", wifi_session_devices(a.session), 2);
    d = device(&a, 2);
    check_true("the one that sent data", d != NULL);
    if (d) {
        check_int("one frame sent", (long)d->frames, 1);
        check_int("one sent to it", (long)d->sent_to, 1);
        check_true("its network", d->has_network &&
                                      !memcmp(d->network, address(1, 1), 6));
        check_close("ten times the amplitude down", d->level_dbfs,
                    net ? net->level_dbfs - 20.0f : 0, 0.5);
    }
    d = device(&a, 3);
    check_true("the one that asks", d != NULL);
    if (d) {
        check_int("two names asked for", d->asked_count, 2);
        check_true("asking is not belonging", !d->has_network);
    }
    check_int("six in the log", wifi_session_logged(a.session), 6);
    e = wifi_session_entry(a.session, 4);
    check_true("the data frame", e && e->believed &&
                                     e->frame.kind == WIFI_KIND_DATA);
    check_true("newest first", wifi_session_entry(a.session, 5)->frame.kind ==
                                   WIFI_KIND_BEACON);
    check_true("no more than that", !wifi_session_entry(a.session, 6));
    check_close("when", wifi_session_entry(a.session, 5)->at,
                (40000 + 400) / 20e6, 2e-6);
    wifi_session_free(a.session);
}

/* Somebody else's contents, anywhere in the session's memory. */
static int holds(const struct air *a, const char *what) {
    size_t size = strlen(what);
    int n, k;

    for (n = 0; n < wifi_session_logged(a->session); n++) {
        const struct wifi_log_entry *e = wifi_session_entry(a->session, n);
        const uint8_t *at = (const uint8_t *)e;

        for (k = 0; k + size <= sizeof(*e); k++)
            if (!memcmp(at + k, what, size))
                return 1;
    }
    return 0;
}

static void test_contents_are_not_kept(void) {
    static const char secret[] = "these are not to be kept";
    struct air a = air_make(6);
    const struct wifi_log_entry *e;

    send(&a, wifi_beacon(1, "Invented", 6, 1));
    send(&a, wifi_data(1, 2, 9, secret, sizeof(secret)));
    quiet(&a, 100000);
    e = wifi_session_entry(a.session, 0);
    check_true("the data frame was read", e && e->believed);
    if (e) {
        check_int("its header and no more", e->kept_length, 26);
        check_int("and its whole length", e->length,
                  26 + (int)sizeof(secret) + 4);
    }
    check_true("no contents in the log", !holds(&a, "not to be kept"));
    check_true("a beacon's name is there", holds(&a, "Invented"));
    wifi_session_free(a.session);
}

static void test_a_hidden_name(void) {
    struct air a = air_make(1);
    struct wifi_octets f = wifi_opening(0x80, 4, 1, 1), g;
    const struct wifi_known_network *net;

    wifi_put_element(&f, 0, "", 0);
    wifi_close(&f);
    send(&a, f);
    quiet(&a, 100000);
    net = wifi_session_network(a.session, 0);
    check_true("hidden", net && net->says.hidden && !net->says.name_length);

    g = wifi_opening(0x50, 4, 2, 1);
    wifi_put_element(&g, 0, "Secretive", 9);
    wifi_close(&g);
    send(&a, g);
    send(&a, f);
    quiet(&a, 100000);
    net = wifi_session_network(a.session, 0);
    check_int("one network", wifi_session_networks(a.session), 1);
    check_true("still said to be hidden", net && net->says.hidden);
    check_true("and its name is known", net && net->says.name_length == 9 &&
                                            !memcmp(net->says.name,
                                                    "Secretive", 9));
    wifi_session_free(a.session);
}

static void test_moves_and_shares(void) {
    struct air a = air_make(1);

    send(&a, wifi_beacon(1, "Invented", 1, 1));
    send(&a, wifi_beacon(2, "Invented", 1, 1));
    quiet(&a, 100000);
    check_int("one name from two is two", wifi_session_networks(a.session), 2);
    wifi_session_tuned(a.session, 11, 1.0f);
    send(&a, wifi_beacon(1, "Invented", 11, 2));
    quiet(&a, 100000);
    check_int("still two", wifi_session_networks(a.session), 2);
    check_int("on the channel it says now",
              wifi_session_find(a.session, address(1, 1))->says.channel, 11);
    check_int("the other where it was",
              wifi_session_find(a.session, address(1, 2))->says.channel, 1);
    wifi_session_free(a.session);
}

/* One heard only in data, then in a beacon. */
static void test_an_access_point_is_not_a_device(void) {
    struct air a = air_make(6);
    struct wifi_octets f = wifi_ack(0);

    /* An acknowledgement to the access point, before anything says it is. */
    f.length = 4;
    wifi_put_address(&f, 1, 1);
    wifi_close(&f);
    send(&a, f);
    quiet(&a, 100000);
    check_int("taken for a device", wifi_session_devices(a.session), 1);
    send(&a, wifi_data(1, 2, 9, "x", 1));
    quiet(&a, 100000);
    check_int("a network nobody described", wifi_session_networks(a.session),
              1);
    check_true("and it says so",
               !wifi_session_network(a.session, 0)->described);
    check_int("one device, the sender", wifi_session_devices(a.session), 1);
    check_true("that one", device(&a, 2) != NULL);
    wifi_session_free(a.session);
}

static void test_full_tables(void) {
    struct air a = air_make(6);
    struct wifi_totals totals;
    int n;

    for (n = 0; n < WIFI_NETWORKS_MAX + 2; n++)
        send(&a, wifi_beacon(n + 1, "Many", 6, 1));
    for (n = 0; n < WIFI_DEVICES_MAX + 3; n++) {
        struct wifi_octets f = wifi_ack(n & 255);

        /* wifi_ack() counts to 255. */
        f.at[8] = (uint8_t)(2 + (n >> 8));
        f.length -= 4;
        wifi_close(&f);
        send(&a, f);
    }
    for (n = 0; n < WIFI_LOG_MAX; n++)
        send(&a, wifi_ack(1));
    quiet(&a, 100000);
    wifi_session_totals(a.session, &totals);
    check_int("as many networks as there is room for",
              wifi_session_networks(a.session), WIFI_NETWORKS_MAX);
    check_int("two gave way", (long)totals.dropped_networks, 2);
    check_true("the one heard longest ago is gone",
               !wifi_session_find(a.session, address(1, 1)));
    check_true("the newest is not",
               wifi_session_find(a.session,
                                 address(1, WIFI_NETWORKS_MAX + 2)) != NULL);
    check_int("as many devices", wifi_session_devices(a.session),
              WIFI_DEVICES_MAX);
    check_true("and some gave way", totals.dropped_devices >= 3);
    check_int("the log is its length", wifi_session_logged(a.session),
              WIFI_LOG_MAX);
    check_int("and counts them all", (long)totals.logged,
              WIFI_NETWORKS_MAX + 2 + WIFI_DEVICES_MAX + 3 + WIFI_LOG_MAX);
    check_true("the oldest in it is an acknowledgement",
               wifi_session_entry(a.session, WIFI_LOG_MAX - 1)->frame.kind ==
                   WIFI_KIND_ACK);
    wifi_session_free(a.session);
}

static void test_the_channels_use(void) {
    static const uint8_t body[1500];
    struct air a = air_make(6);
    struct wifi_totals totals;
    struct wifi_octets f = wifi_data(1, 2, 3, body, 1500);
    uint8_t n_field[48] = { 0 };
    double data = 0.0;
    int n;

    wifi_session_totals(a.session, &totals);
    check_true("nothing known yet", totals.share[WIFI_SHARE_DATA] < 0.0f);
    n_field[2] = n_field[14] = 1;
    a.at = 0;
    while (a.at < 5900000) {
        struct wifi_tx *tx = wifi_tx_frame(0, f.at, f.length, 33);

        data += (double)wifi_tx_pairs(tx);
        send_tx(&a, tx);
        quiet(&a, 60000);
    }
    /* Ten of a newer format in the same second. */
    for (n = 0; n < 10; n++) {
        struct wifi_tx *tx = wifi_tx_newer('n', 400, n_field);

        send_tx(&a, tx);
    }
    while (a.at < 10200000)
        quiet(&a, 200000);
    wifi_session_totals(a.session, &totals);
    check_close("data's share", totals.share[WIFI_SHARE_DATA], data / 1e7,
                0.01);
    check_true("and the newer ones'", totals.share[WIFI_SHARE_UNREAD] > 0.0f);
    check_close("nobody else", totals.share[WIFI_SHARE_OTHER], 0.0, 0.01);
    check_close("heard for", totals.heard_seconds, (double)a.at / 20e6, 1e-6);
    wifi_session_skipped(a.session, 20000000);
    wifi_session_totals(a.session, &totals);
    check_close("a second passed by", totals.skipped_seconds, 1.0, 1e-9);
    check_close("is not quiet air", totals.share[WIFI_SHARE_DATA], data / 1e7,
                0.01);
    wifi_session_free(a.session);
}

/* Listening began part of the way into a tenth of a second. What was heard in
   it is not the next one's. */
static void test_a_part_of_a_stretch(void) {
    static const uint8_t body[1500];
    struct air a = air_make(6);
    struct wifi_totals totals;
    struct wifi_octets f = wifi_data(1, 2, 3, body, 1500);

    while (a.at < 1800000)
        send_tx(&a, wifi_tx_frame(0, f.at, f.length, 33));
    while (a.at < 8100000)
        quiet(&a, 100000);
    wifi_session_totals(a.session, &totals);
    check_close("quiet since", totals.share[WIFI_SHARE_DATA], 0.0, 1e-6);
    wifi_session_free(a.session);
}

/* A frame that fails its check takes no place in the log. */
static void test_a_full_log_keeps_its_oldest(void) {
    struct air a = air_make(6);
    struct wifi_octets f = wifi_ack(2);
    int n;

    send(&a, wifi_beacon(1, "Invented", 6, 1));
    for (n = 1; n < WIFI_LOG_MAX; n++)
        send(&a, f);
    f.at[5] ^= 4;
    send(&a, f);
    quiet(&a, 100000);
    check_int("a full log", wifi_session_logged(a.session), WIFI_LOG_MAX);
    check_true("with its oldest in it",
               wifi_session_entry(a.session, WIFI_LOG_MAX - 1)->believed &&
                   wifi_session_entry(a.session, WIFI_LOG_MAX - 1)
                           ->frame.kind == WIFI_KIND_BEACON);
    wifi_session_free(a.session);
}

static void test_the_look(void) {
    static const uint8_t body[300] = { 7, 1, 200 };
    struct air a = air_make(6);
    struct wifi_octets f = wifi_data(1, 2, 3, body, 300);
    const struct wifi_look *look;
    int n, sorted = 1;

    check_true("nothing to look at", !wifi_session_look(a.session));
    send_tx(&a, wifi_tx_frame(6, f.at, f.length, 33));
    quiet(&a, 100000);
    look = wifi_session_look(a.session);
    check_true("a frame to look at", look != NULL);
    if (look) {
        check_int("its rate", look->rate_kbps, 48000);
        check_true("its points", look->trace.points > 48);
        for (n = 1; n < look->trace.points; n++)
            sorted &= look->trace.point_i[n] >= look->trace.point_i[n - 1];
        check_true("in no order they were sent in", sorted);
    }
    wifi_session_free(a.session);
}

static void test_channels(void) {
    int n, five;

    check_close("channel 1", wifi_channel_hz(1), 2412e6, 0.5);
    check_close("channel 13", wifi_channel_hz(13), 2472e6, 0.5);
    check_close("no channel 14", wifi_channel_hz(14), 0, 0.5);
    for (n = 0; n < wifi_channel_count(); n++)
        check_int("there and back",
                  wifi_channel_of(wifi_channel_hz(wifi_channel_at(n))),
                  wifi_channel_at(n));
    check_close("channel 36", wifi_channel_hz(36), 5180e6, 0.5);
    check_close("channel 48", wifi_channel_hz(48), 5240e6, 0.5);
    check_close("channel 64", wifi_channel_hz(64), 5320e6, 0.5);
    check_close("none between the two parts", wifi_channel_hz(68), 0, 0.5);
    check_close("channel 100", wifi_channel_hz(100), 5500e6, 0.5);
    check_close("channel 140", wifi_channel_hz(140), 5700e6, 0.5);
    check_close("no channel 144", wifi_channel_hz(144), 0, 0.5);
    check_close("nor one between two", wifi_channel_hz(38), 0, 0.5);
    for (n = 0, five = 0; n < wifi_channel_count(); n++)
        five += wifi_channel_band(wifi_channel_at(n)) == WIFI_BAND_5;
    check_int("nineteen of them", five, 19);
    check_int("and thirteen", wifi_channel_count() - five, 13);
    check_int("the gap between the bands", wifi_channel_of(5000e6), 0);
    check_int("between two", wifi_channel_of(2414.5e6), 0);
}

int main(void) {
    test_channels();
    test_a_network_and_its_devices();
    test_contents_are_not_kept();
    test_a_hidden_name();
    test_moves_and_shares();
    test_an_access_point_is_not_a_device();
    test_full_tables();
    test_the_channels_use();
    test_a_part_of_a_stretch();
    test_a_full_log_keeps_its_oldest();
    test_the_look();
    return check_report("WiFi networks, devices and the last frames, as they "
                        "are heard");
}
