#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "tech/wifi_frame.h"
#include "tech/wifi_stream.h"
#include "wifi_b_tx.h"
#include "wifi_frames.h"

/*
 * A third of a second of a channel: beacons at 1 Mb/s, data at 54 and 11,
 * acknowledgements, an 802.11n frame, one frame spoilt, and a burst of
 * something that is no frame at all.
 */
#define PAIRS 6400000
#define MOST 64

struct entry {
    uint64_t at;
    uint32_t pairs;
    int format, rate, length, read, kind;
    uint32_t octets;         /* their own check, as a short name for them */
};

struct log {
    struct entry entries[MOST];
    int count, uses;
    float other[8];
};

static float *si, *sq;

static void took(void *context, const struct wifi_heard *heard) {
    struct log *log = context;
    struct wifi_frame frame;
    struct entry *e;

    if (log->count >= MOST)
        return;
    e = log->entries + log->count++;
    memset(e, 0, sizeof(*e));
    e->at = heard->at;
    e->pairs = heard->pairs;
    e->format = heard->format;
    e->rate = heard->rate_kbps;
    e->length = heard->length;
    e->read = heard->read;
    e->kind = -1;
    check_true("octets go with a frame that read, and no other",
               !heard->octets == !heard->read);
    if (heard->octets) {
        e->octets = wifi_check_sequence(heard->octets, (size_t)heard->length);
        if (!wifi_frame_read(heard->octets, heard->length, &frame))
            e->kind = frame.kind;
    }
}

static void used(void *context, const struct wifi_use *use) {
    struct log *log = context;

    if (log->uses < 8)
        log->other[log->uses++] = use->other;
}

static void send_b(const struct wifi_octets *f, int rate, size_t at) {
    struct wifi_tx_path path = { .snr_db = 200, .offset_hz = 21e3 };
    struct wifi_b_tx *tx = wifi_b_frame(rate, f->at, f->length, rate > 10, 0);

    wifi_b_send(tx, &path, si + at, sq + at, wifi_b_pairs(tx) + 40, 20);
    free(tx);
}

static size_t send_ofdm(struct wifi_tx *tx, size_t at) {
    struct wifi_tx_path path = { .snr_db = 200, .offset_hz = -30e3 };
    size_t pairs = wifi_tx_pairs(tx);

    wifi_tx_send(tx, &path, si + at, sq + at, pairs + 40, 20);
    free(tx);
    return pairs;
}

static void build(void) {
    static const uint8_t contents[900] = "nobody's business";
    uint8_t n_field[48] = { 0 };
    struct wifi_octets f;
    uint32_t seed = 77;
    size_t n;

    si = calloc(PAIRS, sizeof(*si));
    sq = calloc(PAIRS, sizeof(*sq));
    f = wifi_beacon(1, "Invented", 6, 1);
    send_b(&f, 10, 30011);
    f = wifi_data(1, 2, 9, contents, 900);
    send_ofdm(wifi_tx_frame(7, f.at, f.length, 33), 100003);
    f = wifi_ack(2);
    send_ofdm(wifi_tx_frame(4, f.at, f.length, 5), 104700);
    f = wifi_data(1, 2, 10, contents, 900);
    send_b(&f, 110, 400123);
    f = wifi_data(1, 2, 11, contents, 200);
    f.at[60] ^= 4;
    send_ofdm(wifi_tx_frame(2, f.at, f.length, 9), 700000);
    n_field[2] = 1;
    n_field[14] = 1;
    send_ofdm(wifi_tx_newer('n', 400, n_field), 900000);
    /* One that lasts longer than two blocks, over the edge between them. */
    f = wifi_data(1, 2, 12, contents, 900);
    send_b(&f, 20, 1040000);
    f = wifi_asking(3, "Invented", 3);
    send_b(&f, 10, 3900000);
    for (n = 0; n < PAIRS; n++) {
        /* 20 ms of something else, in the second tenth of a second. */
        double more = n >= 2400000 && n < 2800000 ? 1.0 : 0.1;

        si[n] += (float)(more * wifi_tx_normal(&seed));
        sq[n] += (float)(more * wifi_tx_normal(&seed));
    }
}

static int no_b;

static struct wifi_funnel feed(struct log *log, size_t block, uint64_t first,
                               size_t gap_at) {
    struct wifi_stream *s = wifi_stream_make();
    struct wifi_listener to = { took, used, log };
    struct wifi_funnel funnel;
    size_t at, take;

    memset(log, 0, sizeof(*log));
    if (no_b)
        wifi_stream_look_for_b(s, 0);
    for (at = 0; at < PAIRS; at += take) {
        take = PAIRS - at < block ? PAIRS - at : block;
        if (gap_at && at >= gap_at && at < gap_at + block) {
            wifi_stream_reset(s);
            continue;
        }
        wifi_stream_feed(s, si + at, sq + at, take, first + at, &to);
    }
    funnel = *wifi_stream_funnel(s);
    wifi_stream_free(s);
    return funnel;
}

static void test_what_is_there(void) {
    static const struct { int format, rate, read, kind; } want[] = {
        { WIFI_FORMAT_B, 1000, 1, WIFI_KIND_BEACON },
        { WIFI_FORMAT_AG, 54000, 1, WIFI_KIND_DATA },
        { WIFI_FORMAT_AG, 24000, 1, WIFI_KIND_ACK },
        { WIFI_FORMAT_B, 11000, 1, WIFI_KIND_DATA },
        { WIFI_FORMAT_AG, 12000, 0, -1 },
        { WIFI_FORMAT_N, 0, 0, -1 },
        { WIFI_FORMAT_B, 2000, 1, WIFI_KIND_DATA },
        { WIFI_FORMAT_B, 1000, 1, WIFI_KIND_PROBE_REQUEST },
    };
    struct log log;
    struct wifi_funnel funnel = feed(&log, SIZE_MAX / 2, 0, 0);
    int n;

    check_int("eight frames", log.count, 8);
    for (n = 0; n < 8 && n < log.count; n++) {
        const struct entry *e = log.entries + n;

        check_msg(e->format == want[n].format && e->rate == want[n].rate &&
                      e->read == want[n].read && e->kind == want[n].kind,
                  "frame %d: format %d rate %d read %d kind %d\n", n,
                  e->format, e->rate, e->read, e->kind);
    }
    check_int("six of them read", (long)funnel.read, 6);
    check_int("one did not pass its check", (long)funnel.failed, 1);
    check_int("one is of a newer format", (long)funnel.unread, 1);
    check_close("the beacon begins where it was sent",
                (double)log.entries[0].at, 30031, 30);
    check_int("three tenths of a second are over", log.uses, 3);
    check_close("nothing unexplained in the first", log.other[0], 0.0, 0.01);
    check_close("a fifth of the second is somebody else's", log.other[1], 0.2,
                0.01);
}

/* Looked at once and only once, however it comes. */
static void test_any_size_of_block(void) {
    static const size_t sizes[] = { 977, 20000, 131072, 1000003 };
    struct log whole, cut;
    size_t n;
    int k;

    feed(&whole, SIZE_MAX / 2, 0, 0);
    for (n = 0; n < sizeof(sizes) / sizeof(*sizes); n++) {
        feed(&cut, sizes[n], 0, 0);
        check_msg(cut.count == whole.count, "blocks of %zu: %d of %d\n",
                  sizes[n], cut.count, whole.count);
        for (k = 0; k < whole.count; k++)
            check_msg(!memcmp(cut.entries + k, whole.entries + k,
                              sizeof(*cut.entries)),
                      "blocks of %zu: frame %d differs\n", sizes[n], k);
        check_msg(cut.uses == whole.uses &&
                      !memcmp(cut.other, whole.other, sizeof(cut.other)),
                  "blocks of %zu: the channel's use differs\n", sizes[n]);
    }
    /* A stream that was running before, past what 32 bits count. */
    feed(&cut, 131072, 5000000000000u, 0);
    check_int("far into a stream", cut.count, whole.count);
}

/* A block that never came. What was open goes, and what comes after is read. */
static void test_a_gap(void) {
    struct log log;
    int k, whole = 0;

    feed(&log, 131072, 0, 1048576);
    for (k = 0; k < log.count; k++)
        whole += log.entries[k].rate == 2000;
    check_int("the frame it cut is not read", whole, 0);
    check_int("and all the others are", log.count, 7);
}

/* 5 GHz has no 802.11b, and looking costs. */
static void test_without_b(void) {
    struct log log, cut;
    int k;

    no_b = 1;
    feed(&log, SIZE_MAX / 2, 0, 0);
    feed(&cut, 20000, 0, 0);
    no_b = 0;
    check_int("the four that are not 802.11b", log.count, 4);
    for (k = 0; k < log.count; k++)
        check_true("are of the other formats",
                   log.entries[k].format != WIFI_FORMAT_B);
    check_int("however it was cut", cut.count, 4);
}

int main(void) {
    build();
    test_what_is_there();
    test_any_size_of_block();
    test_a_gap();
    test_without_b();
    free(si);
    free(sq);
    return check_report("WiFi frames out of a stream cut anywhere");
}
