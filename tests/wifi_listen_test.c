#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "runtime/acquisition.h"
#include "runtime/wifi_listen.h"
#include "wifi_frames.h"
#include "wifi_tx.h"

/*
 * A receiver with a frame every 7 ms, over and over, and a ring that holds
 * 400 ms of it. What a slow reader passes by is counted, and nothing is heard
 * twice.
 */
#define EVERY 140000
#define RING_SECONDS 0.4
#define BLOCK SAMPLE_BLOCK_PAIRS

static int16_t *air;
static struct device_profile profile;

static void build(void) {
    struct wifi_octets f = wifi_ack(2);
    struct wifi_tx *tx = wifi_tx_frame(4, f.at, f.length, 33);
    struct wifi_tx_path path = { .size = 4000, .offset_hz = 9e3 };
    float *i = calloc(EVERY, sizeof(*i)), *q = calloc(EVERY, sizeof(*q));
    uint32_t seed = 3;
    int n;

    wifi_tx_send(tx, &path, i + 50000, q + 50000, wifi_tx_pairs(tx) + 20, 10);
    air = malloc(2 * EVERY * sizeof(*air));
    for (n = 0; n < EVERY; n++) {
        air[2 * n] = (int16_t)(i[n] + 20 * wifi_tx_normal(&seed));
        air[2 * n + 1] = (int16_t)(q[n] + 20 * wifi_tx_normal(&seed));
    }
    free(i);
    free(q);
    free(tx);
    profile = device_profile_capture("made up", SAMPLE_FORMAT_S16, 32767.5f,
                                     2437e6, WIFI_RATE_HZ);
}

struct rig {
    struct iq_ring ring;
    struct wifi_listen *listen;
    struct wifi_session *session;
    uint64_t at;             /* of the receiver, in the stream */
};

static struct rig *rig_make(void) {
    struct rig *r = calloc(1, sizeof(*r));

    iq_ring_init(&r->ring, RING_SECONDS);
    iq_ring_configure(&r->ring, WIFI_RATE_HZ, SAMPLE_FORMAT_S16, 32767.5f,
                      2437000000u, 0, GAIN_UNIT_TENTHS_DB, 0, 0, NULL, NULL);
    r->listen = wifi_listen_make();
    r->session = wifi_session_make();
    wifi_session_tuned(r->session, 6, 32767.5f);
    return r;
}

static void rig_free(struct rig *r) {
    wifi_listen_free(r->listen);
    wifi_session_free(r->session);
    iq_ring_free(&r->ring);
    free(r);
}

static void receive(struct rig *r, int blocks) {
    static int16_t block[2 * BLOCK];
    int n, k;

    for (n = 0; n < blocks; n++) {
        for (k = 0; k < BLOCK; k++)
            memcpy(block + 2 * k, air + 2 * ((r->at + (uint64_t)k) % EVERY),
                   2 * sizeof(*block));
        iq_ring_push_at(&r->ring, (const unsigned char *)block, sizeof(block),
                        0.0, r->at);
        r->at += BLOCK;
    }
}

static size_t step(struct rig *r, int live) {
    return wifi_listen_step(r->listen, &r->ring, &profile, r->session, live,
                            (double)r->at / WIFI_RATE_HZ);
}

/* Every frame in the log is one that was sent, and none is there twice. */
static void check_once_each(const struct rig *r) {
    double before = 1e9;
    int n, good = 1;

    for (n = 0; n < wifi_session_logged(r->session); n++) {
        double at = wifi_session_entry(r->session, n)->at * WIFI_RATE_HZ;
        double off = at - 50010.0;

        off -= EVERY * (double)(long)(off / EVERY + 0.5);
        good &= off < 20 && off > -20 && at < before * WIFI_RATE_HZ - EVERY / 2;
        before = at / WIFI_RATE_HZ;
    }
    check_true("each where it was sent, and once", good);
}

static void test_keeping_up(void) {
    struct rig *r = rig_make();
    struct wifi_totals totals;
    size_t heard = 0;
    int n;

    /* Six times round the ring, so frames lie across its end and across the
       edges of blocks. */
    for (n = 0; n < 366; n++) {
        receive(r, 1);
        heard += step(r, 1);
    }
    wifi_session_totals(r->session, &totals);
    check_true("all of it was heard", heard == 366u * BLOCK);
    check_close("nothing skipped", totals.skipped_seconds, 0.0, 1e-9);
    check_int("no gaps", (long)totals.gaps, 0);
    check_int("every frame read", (long)totals.funnel.read,
              (366L * BLOCK - 50010) / EVERY + 1);
    check_once_each(r);
    rig_free(r);
}

static void test_a_slow_reader(void) {
    struct rig *r = rig_make();
    struct wifi_totals totals;
    size_t heard = 0, got;
    int n;

    /* It looks in once every 46 to 300 ms, past what the ring holds too. */
    for (n = 0; n < 40; n++) {
        receive(r, n % 10 == 9 ? 100 : 7 + n % 40);
        do {
            got = step(r, 1);
            heard += got;
        } while (got);
    }
    wifi_session_totals(r->session, &totals);
    check_true("it skipped some", totals.skipped_seconds > 1.0);
    check_true("and heard some", totals.heard_seconds > 1.0);
    check_close("and the two are all there was",
                totals.skipped_seconds + totals.heard_seconds,
                (double)r->at / WIFI_RATE_HZ, 1e-6);
    check_close("as it said", totals.heard_seconds,
                (double)heard / WIFI_RATE_HZ, 1e-6);
    check_int("none of it a gap", (long)totals.gaps, 0);
    check_once_each(r);
    rig_free(r);
}

/* A script's recording waits, however slow this is. */
static void test_a_recording_waits(void) {
    struct rig *r = rig_make();
    struct wifi_totals totals;
    size_t got;

    receive(r, 55);
    do
        got = step(r, 0);
    while (got);
    wifi_session_totals(r->session, &totals);
    check_close("nothing skipped", totals.skipped_seconds, 0.0, 1e-9);
    check_close("all heard", totals.heard_seconds,
                55.0 * BLOCK / WIFI_RATE_HZ, 1e-6);
    rig_free(r);
}

static void test_lost_samples(void) {
    struct rig *r = rig_make();
    struct wifi_totals totals;

    receive(r, 8);
    step(r, 1);
    r->at += ACQUISITION_BREAK_PAIRS;
    receive(r, 8);
    step(r, 1);
    wifi_session_totals(r->session, &totals);
    check_int("one gap", (long)totals.gaps, 1);
    check_close("and no time made up for it", totals.skipped_seconds, 0.0,
                1e-9);
    check_close("what came was heard", totals.heard_seconds,
                16.0 * BLOCK / WIFI_RATE_HZ, 1e-6);

    /* Another tuning is not a gap. */
    wifi_listen_restart(r->listen);
    r->at += ACQUISITION_BREAK_PAIRS;
    receive(r, 1);
    step(r, 1);
    wifi_session_totals(r->session, &totals);
    check_int("still one", (long)totals.gaps, 1);
    rig_free(r);
}

/* It begins with what is new, and that is not time passed by. */
static void test_beginning_late(void) {
    struct rig *r = rig_make();
    struct wifi_totals totals;

    receive(r, 55);
    step(r, 1);
    receive(r, 1);
    step(r, 1);
    wifi_session_totals(r->session, &totals);
    check_close("heard from here on", totals.heard_seconds,
                1.0 * BLOCK / WIFI_RATE_HZ, 1e-6);
    check_close("with nothing skipped", totals.skipped_seconds, 0.0, 1e-9);
    rig_free(r);
}

int main(void) {
    build();
    test_keeping_up();
    test_a_slow_reader();
    test_a_recording_waits();
    test_lost_samples();
    test_beginning_late();
    return check_report("WiFi's samples from the ring, each once, and the time "
                        "passed by");
}
