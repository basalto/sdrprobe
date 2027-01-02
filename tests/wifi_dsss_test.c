#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "tech/wifi_dsss.h"
#include "wifi_b_tx.h"

static struct wifi_phy_frame got;
static enum wifi_phy_result last;
static float si[400000], sq[400000];
static struct wifi_code codes[2500];

static int goes_through(int rate, int length, int quick, int spoil,
                        const struct wifi_tx_path *path) {
    static uint8_t octets[4096];
    uint32_t state = path->seed * 31 + 7;
    struct wifi_b_tx *tx;
    size_t count, c, all;
    int n;

    for (n = 0; n < length; n++)
        octets[n] = (uint8_t)wifi_tx_random(&state);
    tx = wifi_b_frame(rate, octets, length, quick, spoil);
    count = wifi_b_pairs(tx) + 3000;
    memset(si, 0, count * sizeof(*si));
    memset(sq, 0, count * sizeof(*sq));
    wifi_b_send(tx, path, si, sq, count, 1000 + 1.37 * path->seed);
    free(tx);
    all = (count - WIFI_CODE_SPAN) / WIFI_CODE_PAIRS;
    wifi_dsss_codes(si, sq, all, codes);
    last = WIFI_PHY_NOTHING;
    for (c = 0; c < all; c++) {
        if (!wifi_dsss_opens(codes + c))
            continue;
        last = wifi_dsss_read(si, sq, count,
                              c * WIFI_CODE_PAIRS + (size_t)codes[c].phase,
                              &got);
        if (last != WIFI_PHY_NOTHING)
            break;
    }
    return last == WIFI_PHY_OCTETS && got.length == length &&
           got.rate_kbps == rate * 100 &&
           !memcmp(got.octets, octets, (size_t)length);
}

static int of_twenty(int rate, int length, int quick, struct wifi_tx_path path) {
    int n, good = 0;

    for (n = 0; n < 20; n++) {
        path.seed = (uint32_t)n;
        good += goes_through(rate, length, quick, 0, &path);
    }
    return good;
}

static const int rates[4] = { 10, 20, 55, 110 };

static void test_every_rate(void) {
    struct wifi_tx_path clean = { .snr_db = 20 };
    int r, side, quick, length;

    for (r = 0; r < 4; r++)
        for (quick = r == 0 ? 0 : 1; quick >= 0; quick--) {
            check_msg(of_twenty(rates[r], 200, quick, clean) == 20,
                      "%d00 kb/s, preamble %d\n", rates[r], quick);
            for (side = -1; side <= 1; side += 2) {
                struct wifi_tx_path off = { .snr_db = 20,
                                            .offset_hz = side * 99e3,
                                            .clock_ppm = side * 40.0 };

                check_msg(of_twenty(rates[r], 400, quick, off) == 20,
                          "%d00 kb/s, preamble %d, %+d ppm\n", rates[r], quick,
                          side * 40);
                check_close("and the offset is said", got.offset_hz,
                            side * 99e3, 1000.0);
            }
        }
    /* Every remainder a length at 11 Mb/s can leave. */
    for (length = 40; length < 62; length++)
        check_msg(goes_through(110, length, 1, 0, &clean),
                  "%d octets at 11 Mb/s: %d\n", length, got.length);
}

/* Over the noise as it is sent, and not stopped by the shape of a chip. */
static void test_the_level_is_said(void) {
    int snr, r;

    for (snr = 0; snr <= 25; snr += 5)
        for (r = 0; r < 4; r += 3) {
            struct wifi_tx_path path = { .snr_db = snr + 0.01,
                                         .offset_hz = 40e3 };

            goes_through(rates[r], 200, 0, 0, &path);
            check_close("the level over the noise", got.snr_db, snr, 2.0);
        }
}

/* The longest frame at 5.5 and at 11 Mb/s, in which two clocks 40 ppm apart
   come apart by more than a chip. */
static void test_a_long_frame_and_two_clocks(void) {
    int r, side;

    for (r = 2; r < 4; r++)
        for (side = -1; side <= 1; side += 2) {
            struct wifi_tx_path path = { .snr_db = 15, .clock_ppm = side * 40.0,
                                         .offset_hz = side * 99e3 };

            check_msg(goes_through(rates[r], 4000, 0, 0, &path),
                      "4000 octets at %d00 kb/s, %+d ppm\n", rates[r], side * 40);
        }
}

/* Three in four of 120 octets at these, and hardly one of twenty 3 dB below. */
static void test_the_level_each_rate_stops_at(void) {
    static const int stops[4] = { -3, 2, 1, 4 };
    int r;

    for (r = 0; r < 4; r++) {
        struct wifi_tx_path at = { .snr_db = stops[r] + 0.01 };
        struct wifi_tx_path under = { .snr_db = stops[r] - 2.99 };
        int good = of_twenty(rates[r], 120, r > 0, at);

        check_msg(good >= 13, "%d00 kb/s at %d dB: %d of 20\n", rates[r],
                  stops[r], good);
        good = of_twenty(rates[r], 120, r > 0, under);
        check_msg(good <= 2, "%d00 kb/s at %d dB: %d of 20\n", rates[r],
                  stops[r] - 3, good);
    }
}

static void test_echoes(void) {
    int r, later;

    for (r = 0; r < 4; r++)
        for (later = 1; later <= 9; later += 2) {
            struct wifi_tx_path path = { .snr_db = 25, .echo_pairs = later,
                                         .echo = 0.4 };
            int good = of_twenty(rates[r], 120, r > 0, path);

            check_msg(good == 20, "%d00 kb/s, an echo %d samples on: %d\n",
                      rates[r], later, good);
        }
}

/* The header's own check: a bit of its length turned over, and no frame. */
static void test_a_spoilt_header(void) {
    struct wifi_tx_path path = { .snr_db = 20, .seed = 3 };
    int quick;

    for (quick = 0; quick < 2; quick++) {
        check_true("nothing is read",
                   !goes_through(20, 60, quick, 1, &path));
        check_int("the header is what stopped it", last, WIFI_PHY_BAD_SIGNAL);
    }
}

static void test_noise(void) {
    uint32_t seed = 12;
    int turn, opened = 0, began = 0;
    size_t n, c;

    for (turn = 0; turn < 12; turn++) {
        for (n = 0; n < 400000; n++) {
            si[n] = (float)wifi_tx_normal(&seed);
            sq[n] = (float)wifi_tx_normal(&seed);
        }
        wifi_dsss_codes(si, sq, 2400, codes);
        for (c = 0; c < 2400; c++) {
            if (!wifi_dsss_opens(codes + c))
                continue;
            opened++;
            began += wifi_dsss_read(si, sq, 400000, c * WIFI_CODE_PAIRS +
                                    (size_t)codes[c].phase, &got) !=
                     WIFI_PHY_NOTHING;
        }
    }
    check_msg(opened <= 3, "noise opened %d times\n", opened);
    check_int("and never began a frame", began, 0);
}

int main(void) {
    test_every_rate();
    test_the_level_is_said();
    test_a_long_frame_and_two_clocks();
    test_the_level_each_rate_stops_at();
    test_echoes();
    test_a_spoilt_header();
    test_noise();
    return check_report("an 802.11b frame, from samples to octets");
}
