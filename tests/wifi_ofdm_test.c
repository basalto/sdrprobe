#include <stdint.h>

#include "check.h"
#include "tech/wifi_ofdm.h"
#include "wifi_annex.h"
#include "wifi_tx.h"

/* The published packet with quiet either side, scaled as a receiver would. */
static void test_the_standards_own_packet(void) {
    static float i[3000], q[3000];
    static struct wifi_ofdm_chunk chunks[180];
    static struct wifi_phy_frame frame;
    size_t n, c;
    int skip;

    for (n = 0; n < 881; n++) {
        i[500 + n] = 3.0f * wifi_annex_packet[n][0];
        q[500 + n] = 3.0f * wifi_annex_packet[n][1];
    }
    wifi_ofdm_chunks(i, q, 180, chunks);
    for (c = 0; c < 160 && !wifi_ofdm_opens(chunks + c, &skip); c += skip)
        ;
    check_msg(c >= 25 && c <= 32, "the annex's packet opens at %zu\n", c * 16);
    check_int("it is read whole", wifi_ofdm_read(i, q, 3000, c * 16, &frame),
              WIFI_PHY_OCTETS);
    check_msg(frame.start >= 496 && frame.start <= 504,
              "it starts at 500, and %zu was said\n", frame.start);
    check_int("at 36 Mb/s", frame.rate_kbps, 36000);
    check_int("of 100 octets", frame.length, 100);
    check_true("and they are the annex's message",
               !memcmp(frame.octets, wifi_annex_message, 100));
}

/* The checks' own sender against the same packet, sample for sample. The
   annex blends each part into the next over the one sample between them, and
   its packet is scrambled from all ones and not from the 1011101 its text
   names: no other start comes nearer than 0.3. */
static void test_the_sender_sends_it_too(void) {
    struct wifi_tx *tx = wifi_tx_frame(5, wifi_annex_message, 100, 0x7f);
    double worst = 0;
    int n;

    check_size("as many samples", wifi_tx_pairs(tx), 880);
    for (n = 1; n < 880; n++) {
        double re, im;

        if (n == 160 || (n >= 320 && n % 80 == 0))
            continue;
        wifi_tx_at(tx, n, &re, &im);
        worst = fmax(worst, fabs(re - wifi_annex_packet[n][0] / 1000.0));
        worst = fmax(worst, fabs(im - wifi_annex_packet[n][1] / 1000.0));
    }
    check_msg(worst < 0.0011, "the sender is %.4f from the annex\n", worst);
    free(tx);
}

/* One frame over one path. Returns whether the octets came back. */
static struct wifi_phy_frame got;
static enum wifi_phy_result last;

static int goes_through(int rate, int length, const struct wifi_tx_path *path) {
    static float i[160000], q[160000];
    static struct wifi_ofdm_chunk chunks[9000];
    static uint8_t octets[4096];
    uint32_t state = path->seed * 77 + 5;
    struct wifi_tx *tx;
    size_t count, start = 700 + path->seed % 16, c, all;
    int n, skip;

    for (n = 0; n < length; n++)
        octets[n] = (uint8_t)wifi_tx_random(&state);
    tx = wifi_tx_frame(rate, octets, length, 1 + (int)(path->seed % 127));
    count = wifi_tx_pairs(tx) + 2000;
    memset(i, 0, count * sizeof(*i));
    memset(q, 0, count * sizeof(*q));
    wifi_tx_send(tx, path, i, q, count, start);
    free(tx);
    all = count / 16 - 1;
    wifi_ofdm_chunks(i, q, all, chunks);
    last = WIFI_PHY_NOTHING;
    for (c = 0; c + WIFI_OFDM_OPENING < all; c += skip) {
        if (!wifi_ofdm_opens(chunks + c, &skip))
            continue;
        last = wifi_ofdm_read(i, q, count, c * 16, &got);
        if (last != WIFI_PHY_NOTHING)
            break;
    }
    return last == WIFI_PHY_OCTETS && got.length == length &&
           got.rate_kbps == wifi_tx_rates[rate][0] &&
           !memcmp(got.octets, octets, (size_t)length);
}

static int of_twenty(int rate, int length, struct wifi_tx_path path) {
    int n, good = 0;

    for (n = 0; n < 20; n++) {
        path.seed = 100 * (uint32_t)rate + (uint32_t)n;
        good += goes_through(rate, length, &path);
    }
    return good;
}

static void test_every_rate(void) {
    struct wifi_tx_path clean = { .snr_db = 32 };
    int rate, side;

    for (rate = 0; rate < 8; rate++) {
        check_msg(of_twenty(rate, 200, clean) == 20, "%d kb/s at 32 dB\n",
                  wifi_tx_rates[rate][0]);
        /* 20 ppm of 2484 MHz and the same of the sample clock, each way. */
        for (side = -1; side <= 1; side += 2) {
            struct wifi_tx_path off = { .snr_db = 32, .offset_hz = side * 49.7e3,
                                        .clock_ppm = side * 20.0 };

            check_msg(of_twenty(rate, 200, off) == 20,
                      "%d kb/s, %+d ppm out\n", wifi_tx_rates[rate][0],
                      side * 20);
            check_close("and the offset is said", got.offset_hz, side * 49.7e3,
                        600.0);
        }
    }
}

/* The longest frame at the slowest rate is 5.5 ms, in which 40 ppm is over
   four samples. */
static void test_a_long_frame_and_two_clocks(void) {
    struct wifi_tx_path off = { .snr_db = 20, .offset_hz = -99e3,
                                .clock_ppm = -40.0 };

    check_true("4095 octets at 6 Mb/s, 40 ppm slow",
               goes_through(0, 4095, &off));
    off.clock_ppm = 40.0;
    off.offset_hz = 99e3;
    check_true("and 40 ppm fast", goes_through(0, 4095, &off));
}

/* The guard is 16 samples, and 6 of them are spent on the first path. */
static void test_echoes_inside_the_guard(void) {
    int rate, later;

    for (rate = 0; rate < 8; rate += 1)
        for (later = 1; later <= 10; later += 3) {
            struct wifi_tx_path path = { .snr_db = 35, .echo_pairs = later,
                                         .echo = 0.5 };

            check_msg(of_twenty(rate, 120, path) >= 19,
                      "%d kb/s with an echo %d samples on\n",
                      wifi_tx_rates[rate][0], later);
        }
}

/* Where each rate stops: three frames in four of 120 octets come through at
   these decibels over the noise, and hardly one of 20 three below. */
static void test_the_level_each_rate_stops_at(void) {
    static const int stops[8] = { 3, 4, 6, 8, 10, 13, 17, 18 };
    int rate;

    for (rate = 0; rate < 8; rate++) {
        struct wifi_tx_path at = { .snr_db = stops[rate] + 0.01 };
        struct wifi_tx_path under = { .snr_db = stops[rate] - 2.99 };
        int good = of_twenty(rate, 120, at);

        check_msg(good >= 14, "%d kb/s at %d dB: %d of 20\n",
                  wifi_tx_rates[rate][0], stops[rate], good);
        good = of_twenty(rate, 120, under);
        check_msg(good <= 2, "%d kb/s at %d dB: %d of 20\n",
                  wifi_tx_rates[rate][0], stops[rate] - 3, good);
    }
}

/* What is made of noise, in a quarter of a second of it. */
static void test_noise(void) {
    enum { PAIRS = 5000000 };
    float *i = calloc(PAIRS, sizeof(*i)), *q = calloc(PAIRS, sizeof(*q));
    struct wifi_ofdm_chunk *chunks = calloc(PAIRS / 16, sizeof(*chunks));
    uint32_t seed = 3;
    size_t n, c, all = PAIRS / 16 - 1;
    int opened = 0, known = 0, skip;

    for (n = 0; n < PAIRS; n++) {
        i[n] = (float)(20 * wifi_tx_normal(&seed));
        q[n] = (float)(20 * wifi_tx_normal(&seed));
    }
    wifi_ofdm_chunks(i, q, all, chunks);
    for (c = 0; c + WIFI_OFDM_OPENING < all; c += (size_t)skip) {
        if (!wifi_ofdm_opens(chunks + c, &skip))
            continue;
        opened++;
        known += wifi_ofdm_read(i, q, PAIRS, c * 16, &got) != WIFI_PHY_NOTHING;
    }
    check_msg(opened <= 2, "noise opened %d times\n", opened);
    check_int("and never had the known symbol in it", known, 0);
    /* A narrow carrier that stays, which repeats as well as a preamble does. */
    for (n = 0; n < PAIRS; n++) {
        i[n] += (float)(200 * cos(0.31 * (double)n));
        q[n] += (float)(200 * sin(0.31 * (double)n));
    }
    wifi_ofdm_chunks(i, q, all, chunks);
    for (c = 0, opened = 0; c + WIFI_OFDM_OPENING < all; c += (size_t)skip)
        opened += wifi_ofdm_opens(chunks + c, &skip);
    check_int("a carrier does not open a frame", opened, 0);
    free(i);
    free(q);
    free(chunks);
}

/* Less than a frame: it says how much it wants, and that is enough. */
static void test_a_cut_frame(void) {
    static float i[20000], q[20000];
    struct wifi_tx_path path = { .snr_db = 30 };
    struct wifi_tx *tx = wifi_tx_frame(2, wifi_annex_message, 100, 9);
    size_t have = 600, asked = 0;
    enum wifi_phy_result result;

    wifi_tx_send(tx, &path, i, q, 20000, 160);
    while ((result = wifi_ofdm_read(i, q, have, 112, &got)) == WIFI_PHY_MORE) {
        check_msg(got.need > have, "%zu wanted of %zu\n", got.need, have);
        if (got.need <= have)
            break;
        have = got.need;
        asked++;
    }
    check_int("read when it had what it asked for", result, WIFI_PHY_OCTETS);
    check_msg(asked <= 3, "asked %zu times\n", asked);
    check_msg(have <= 160 + wifi_tx_pairs(tx) + 32, "wanted %zu\n", have);
    check_msg(got.end >= 155 + wifi_tx_pairs(tx) &&
                  got.end <= 165 + wifi_tx_pairs(tx), "ends at %zu\n", got.end);
    free(tx);
}

static enum wifi_phy_result newer(char format, int length,
                                   const uint8_t *bits, int spoilt) {
    static float i[4000], q[4000];
    struct wifi_tx_path path = { .snr_db = 15, .offset_hz = 30e3 };
    struct wifi_tx *tx = wifi_tx_newer(format, length, bits);
    int k;

    /* One bit of the format's own field, past what its code puts right. */
    for (k = 8; k < 48 && spoilt; k++) {
        tx->re[format == 'x' ? 2 : 1][k] *= -1;
        tx->im[1][k] *= -1;
    }
    memset(i, 0, sizeof(i));
    memset(q, 0, sizeof(q));
    wifi_tx_send(tx, &path, i, q, 4000, 400);
    free(tx);
    return wifi_ofdm_read(i, q, 4000, 352, &got);
}

static void test_newer_formats(void) {
    uint8_t n[48] = { 0 }, c[48] = { 0 }, x[52] = { 0 };

    n[2] = 1;                /* its rate, 4 */
    n[7] = 1;                /* 40 MHz */
    n[8 + 4] = n[8 + 10] = 1;        /* 1040 octets */
    check_int("802.11n", newer('n', 300, n, 0), WIFI_PHY_UNREAD);
    check_int("is called that", got.format, WIFI_FORMAT_N);
    check_int("with its length", got.length, 1040);
    check_int("and its width", got.width_mhz, 40);
    /* 300 octets at 6 Mb/s are 101 symbols. */
    check_close("its end is in the signal field", (double)got.end,
                400 + 320 + 80 * 102, 8);
    check_true("802.11n with its check spoilt is not one",
               newer('n', 9, n, 1) != WIFI_PHY_UNREAD);

    c[1] = 1;
    check_int("802.11ac", newer('c', 300, c, 0), WIFI_PHY_UNREAD);
    check_int("is called that", got.format, WIFI_FORMAT_AC);
    check_int("which has no length to give", got.length, 0);
    check_int("but a width", got.width_mhz, 80);
    check_true("802.11ac with its check spoilt is not one",
               newer('c', 9, c, 1) != WIFI_PHY_UNREAD);

    x[0] = 1;
    x[19] = 1;
    check_int("802.11ax", newer('x', 301, x, 0), WIFI_PHY_UNREAD);
    check_int("is called that", got.format, WIFI_FORMAT_AX);
    check_int("with its width", got.width_mhz, 40);
    check_true("802.11ax with its check spoilt is not one",
               newer('x', 10, x, 1) != WIFI_PHY_UNREAD);
    check_true("and the same with a length that is not one of its",
               newer('x', 300, x, 0) != WIFI_PHY_UNREAD);
}

/* The check in those fields, against the worked one: 802.11-2020, 19.3.9.4.4
   gives the 34 bits below, whose check is 10101000. */
static void test_the_signal_fields_check(void) {
    static const char field[] = "1111000100100110000000001110000000";
    uint8_t bits[34];
    int n;

    for (n = 0; n < 34; n++)
        bits[n] = (uint8_t)(field[n] - '0');
    check_int("the standard's own", wifi_signal_crc8(bits, 34), 0xa8);
}

int main(void) {
    test_every_rate();
    test_a_long_frame_and_two_clocks();
    test_echoes_inside_the_guard();
    test_the_level_each_rate_stops_at();
    test_noise();
    test_a_cut_frame();
    test_the_signal_fields_check();
    test_newer_formats();
    test_the_sender_sends_it_too();
    test_the_standards_own_packet();
    return check_report("an 802.11a/g frame, from samples to octets");
}
