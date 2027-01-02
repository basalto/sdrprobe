#ifndef WIFI_B_TX_H
#define WIFI_B_TX_H

#include "wifi_tx.h"

/*
 * An 802.11b sender for the checks, written from 802.11-2020 clauses 15 and 16
 * and sharing nothing with the receiver: chips as quarter turns, shaped by a
 * raised cosine that fits in 20 MHz.
 */

struct wifi_b_tx {
    int count;
    unsigned char turns[200000];     /* of each chip, quarters */
};

struct wifi_b_state {
    struct wifi_b_tx *tx;
    int scrambler, phase;
};

static inline int wifi_b_scramble(struct wifi_b_state *s, int bit) {
    int out = bit ^ (s->scrambler >> 3 & 1) ^ (s->scrambler >> 6 & 1);

    s->scrambler = (s->scrambler << 1 | out) & 0x7f;
    return out;
}

/* One microsecond of the code, turned on by this much from the last. */
static inline void wifi_b_code(struct wifi_b_state *s, int turn) {
    static const int code[11] = { 1, 0, 1, 1, 0, 1, 1, 1, 0, 0, 0 };
    int k;

    s->phase = (s->phase + turn) & 3;
    for (k = 0; k < 11; k++)
        s->tx->turns[s->tx->count++] =
            (unsigned char)((s->phase + (code[k] ? 0 : 2)) & 3);
}

static inline int wifi_b_turn(int first, int second) {
    return first ? (second ? 2 : 3) : (second ? 1 : 0);
}

static inline void wifi_b_bits(struct wifi_b_state *s, unsigned value,
                               int count, int pairs) {
    int n;

    for (n = 0; n < count; n++) {
        int bit = wifi_b_scramble(s, (int)(value >> n & 1));

        if (pairs) {
            n++;
            wifi_b_code(s, wifi_b_turn(bit,
                                       wifi_b_scramble(s, value >> n & 1)));
        } else {
            wifi_b_code(s, bit ? 2 : 0);
        }
    }
}

/* `rate` in 100 kb/s: 10, 20, 55 or 110. `quick` is the short preamble.
   `spoil` turns over one bit of the header. */
static inline struct wifi_b_tx *wifi_b_frame(int rate, const uint8_t *octets,
                                             int length, int quick,
                                             int spoil) {
    struct wifi_b_tx *tx = calloc(1, sizeof(*tx));
    struct wifi_b_state s = { .tx = tx, .scrambler = quick ? 0x1b : 0x6c };
    int us, extra = 0, k, n, at;
    unsigned header, reg = 0xffff, sent = 0;

    for (k = 0; k < (quick ? 56 : 128); k++)
        wifi_b_bits(&s, !quick, 1, 0);
    wifi_b_bits(&s, quick ? 0x05cf : 0xf3a0, 16, 0);
    us = (length * 80 + rate - 1) / rate;
    if (rate == 110)
        extra = us * 11 / 8 > length;
    header = (unsigned)rate | (unsigned)extra << 15 | (unsigned)us << 16;
    for (k = 0; k < 32; k++) {
        unsigned back = (reg >> 15 ^ header >> k) & 1;
        reg = (reg << 1 & 0xffff) ^ (back ? 0x1021 : 0);
    }
    for (k = 0; k < 16; k++)
        sent |= (~reg >> (15 - k) & 1) << k;
    wifi_b_bits(&s, header ^ (spoil ? 1u << 18 : 0), 32, quick);
    wifi_b_bits(&s, sent, 16, quick);
    if (rate <= 20) {
        for (k = 0; k < length; k++)
            wifi_b_bits(&s, octets[k], 8, rate == 20);
        return tx;
    }
    for (k = 0, at = 0; at < length * 8; k++) {
        static const int sign[8] = { 0, 0, 0, 2, 0, 0, 2, 0 };
        int d[8], two, three, four, per = rate == 110 ? 8 : 4;

        for (n = 0; n < per; n++, at++)
            d[n] = wifi_b_scramble(&s, octets[at / 8] >> at % 8 & 1);
        s.phase = (s.phase + wifi_b_turn(d[0], d[1]) + (k & 1 ? 2 : 0)) & 3;
        if (rate == 110) {
            two = 2 * d[2] + d[3];
            three = 2 * d[4] + d[5];
            four = 2 * d[6] + d[7];
        } else {
            two = 2 * d[2] + 1;
            three = 0;
            four = 2 * d[3];
        }
        {
            int c[8] = { two + three + four, three + four, two + four, four,
                         two + three, three, two, 0 };
            for (n = 0; n < 8; n++)
                tx->turns[tx->count++] =
                    (unsigned char)((s.phase + c[n] + sign[n]) & 3);
        }
    }
    return tx;
}

static inline size_t wifi_b_pairs(const struct wifi_b_tx *tx) {
    return (size_t)ceil(tx->count * 20.0 / 11.0);
}

/* The signal at `t` samples after it began, a rolloff of 0.6. */
static inline void wifi_b_at(const struct wifi_b_tx *tx, double t, double *re,
                             double *im) {
    static const double cosine[4] = { 1, 0, -1, 0 }, sine[4] = { 0, 1, 0, -1 };
    double at = t * 11.0 / 20.0 - 0.5;
    int middle = (int)floor(at), k;

    *re = *im = 0;
    for (k = middle - 4; k <= middle + 5; k++) {
        double x = at - k, y = 1.2 * x, shape;

        if (k < 0 || k >= tx->count)
            continue;
        shape = fabs(x) < 1e-9 ? 1 : sin(M_PI * x) / (M_PI * x);
        shape *= fabs(1 - y * y) < 1e-6 ? M_PI / 4
                                        : cos(M_PI * 0.6 * x) / (1 - y * y);
        *re += shape * cosine[tx->turns[k]];
        *im += shape * sine[tx->turns[k]];
    }
}

/* Over a path, added to what is there, with the noise. Power is about 1. */
static inline void wifi_b_send(const struct wifi_b_tx *tx,
                               const struct wifi_tx_path *path, float *i,
                               float *q, size_t count, double start) {
    double sigma = sqrt(0.5 * pow(10, -path->snr_db / 10));
    uint32_t seed = path->seed + 99;
    size_t n;

    for (n = 0; n < count; n++) {
        double t = ((double)n - start) * (1 + path->clock_ppm * 1e-6);
        double turn = 2 * M_PI * path->offset_hz * (double)n / 20e6;
        double a, b, c, d, more;

        wifi_b_at(tx, t, &a, &b);
        if (path->echo != 0) {
            wifi_b_at(tx, t - path->echo_pairs, &c, &d);
            a += path->echo * c;
            b += path->echo * d;
        }
        more = sigma * wifi_tx_normal(&seed);
        i[n] += (float)(a * cos(turn) - b * sin(turn) + more);
        more = sigma * wifi_tx_normal(&seed);
        q[n] += (float)(a * sin(turn) + b * cos(turn) + more);
    }
}

#endif
