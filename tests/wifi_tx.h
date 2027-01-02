#ifndef WIFI_TX_H
#define WIFI_TX_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/*
 * An 802.11a/g sender for the checks, written from the standard's text and not
 * from the receiver, and held to the annex's packet in check-wifi-ofdm.
 *
 * It works a frame out as carriers, and a sample as their sum at any moment,
 * so a sender whose clock runs fast is one more multiplication.
 */

#define WIFI_TX_SYMBOLS 1400

struct wifi_tx {
    double re[WIFI_TX_SYMBOLS][57], im[WIFI_TX_SYMBOLS][57];  /* -28 to 28 */
    int symbols;             /* the signal field is the first */
};

static const int wifi_tx_rates[8][4] = {
    /* kb/s, field, bits a carrier, and pairs to a puncturing pattern */
    { 6000, 0xd, 1, 1 },  { 9000, 0xf, 1, 3 },
    { 12000, 0x5, 2, 1 }, { 18000, 0x7, 2, 3 },
    { 24000, 0x9, 4, 1 }, { 36000, 0xb, 4, 3 },
    { 48000, 0x1, 6, 2 }, { 54000, 0x3, 6, 3 }
};

static inline int wifi_tx_pilot(int n) {
    /* The scrambler's sequence from all ones, a one being minus. */
    int state = 0x7f, k, bit = 0;

    for (k = 0; k <= n % 127; k++) {
        bit = ((state >> 6) ^ (state >> 3)) & 1;
        state = ((state << 1) | bit) & 0x7f;
    }
    return bit ? -1 : 1;
}

static inline double wifi_tx_level(const uint8_t *b, int half) {
    /* Table 17-7 to 17-12, by looking them up. */
    static const double two[4] = { -3, 3, -1, 1 };
    static const double three[8] = { -7, 7, -1, 1, -5, 5, -3, 3 };

    if (half == 1)
        return b[0] ? 1 : -1;
    if (half == 2)
        return two[b[0] + 2 * b[1]];
    return three[b[0] + 2 * b[1] + 4 * b[2]];
}

/* Coded bits for one symbol onto its carriers; `turned` puts one bit a carrier
   on the other axis, as the newer formats' signal fields do. */
static inline void wifi_tx_symbol(struct wifi_tx *tx, const uint8_t *coded,
                                  int bits, int turned) {
    static const double scale[7] = { 0, 1, 1.4142135623730951, 0,
                                     3.1622776601683795, 0,
                                     6.48074069840786 };
    int n = 48 * bits, s = bits / 2 > 1 ? bits / 2 : 1, k, c, at = 0;
    int index = tx->symbols++;
    uint8_t mixed[288];
    double sign = wifi_tx_pilot(index);

    for (k = 0; k < n; k++) {
        int i = (n / 16) * (k % 16) + k / 16;
        int j = s * (i / s) + (i + n - (16 * i) / n) % s;
        mixed[j] = coded[k];
    }
    for (c = -26; c <= 26; c++) {
        double *re = &tx->re[index][c + 28], *im = &tx->im[index][c + 28];

        if (!c)
            continue;
        if (c == -21 || c == -7 || c == 7 || c == 21) {
            *re = c == 21 ? -sign : sign;
            continue;
        }
        if (bits == 1) {
            *(turned ? im : re) = mixed[at] ? 1 : -1;
            at++;
            continue;
        }
        *re = wifi_tx_level(mixed + at, bits / 2) / scale[bits];
        *im = wifi_tx_level(mixed + at + bits / 2, bits / 2) / scale[bits];
        at += bits;
    }
}

/* Rate 1/2, generators 133 and 171, from a clear register. */
static inline void wifi_tx_code(const uint8_t *in, int count, uint8_t *out) {
    int n, k;

    for (n = 0; n < count; n++) {
        int past[7];
        for (k = 0; k < 7; k++)
            past[k] = n >= k ? in[n - k] : 0;
        out[2 * n] = (uint8_t)(past[0] ^ past[2] ^ past[3] ^ past[5] ^ past[6]);
        out[2 * n + 1] =
            (uint8_t)(past[0] ^ past[1] ^ past[2] ^ past[3] ^ past[6]);
    }
}

static inline void wifi_tx_signal(struct wifi_tx *tx, int rate, int length) {
    uint8_t bits[24] = { 0 }, coded[48];
    int n, parity = 0;

    for (n = 0; n < 4; n++)
        bits[n] = (uint8_t)(wifi_tx_rates[rate][1] >> (3 - n) & 1);
    for (n = 0; n < 12; n++)
        bits[5 + n] = (uint8_t)(length >> n & 1);
    for (n = 0; n < 17; n++)
        parity ^= bits[n];
    bits[17] = (uint8_t)parity;
    wifi_tx_code(bits, 24, coded);
    wifi_tx_symbol(tx, coded, 1, 0);
}

static inline struct wifi_tx *wifi_tx_frame(int rate, const uint8_t *octets,
                                            int length, int seed) {
    static uint8_t bits[16 + 8 * 4096 + 6 + 300], coded[2 * sizeof(bits)];
    static uint8_t sent[2 * sizeof(bits)];
    struct wifi_tx *tx = calloc(1, sizeof(*tx));
    const int *r = wifi_tx_rates[rate];
    int in_symbol = 48 * r[2], of = r[3];
    int data = of == 1 ? in_symbol / 2
                       : in_symbol * (of == 3 ? 3 : 2) / (of == 3 ? 4 : 3);
    int symbols = (16 + 8 * length + 6 + data - 1) / data;
    int total = symbols * data, n, k, at = 0;

    memset(bits, 0, sizeof(bits));
    for (n = 0; n < length; n++)
        for (k = 0; k < 8; k++)
            bits[16 + 8 * n + k] = (uint8_t)(octets[n] >> k & 1);
    for (n = 0; n < total; n++) {
        int bit = ((seed >> 6) ^ (seed >> 3)) & 1;
        seed = ((seed << 1) | bit) & 0x7f;
        bits[n] ^= (uint8_t)bit;
    }
    memset(bits + 16 + 8 * length, 0, 6);
    wifi_tx_code(bits, total, coded);
    for (n = 0; n < total; n++) {
        int phase = n % of;
        if (of == 1 || phase != 2)
            sent[at++] = coded[2 * n];
        if (of == 1 || phase != 1)
            sent[at++] = coded[2 * n + 1];
    }
    wifi_tx_signal(tx, rate, length);
    for (n = 0; n < symbols; n++)
        wifi_tx_symbol(tx, sent + n * in_symbol, r[2], 0);
    return tx;
}

/* What opens a frame of a newer format: a signal field of 6 Mb/s and `length`,
   and two symbols of the format's own. 'n' and 'c' are 48 bits with an
   eight-bit check at 34; 'x' is 52 with four bits at 42, on 52 carriers, and
   the signal field sent twice. `bits` has the check's place left clear. */
static inline struct wifi_tx *wifi_tx_newer(char format, int length,
                                            const uint8_t *bits) {
    struct wifi_tx *tx = calloc(1, sizeof(*tx));
    int count = format == 'x' ? 52 : 48, checked = format == 'x' ? 42 : 34;
    int n, k, c, reg = 0xff;
    uint8_t all[52], coded[104], none[48] = { 0 };

    memcpy(all, bits, (size_t)count);
    for (n = 0; n < checked; n++) {
        int back = (reg >> 7 & 1) ^ all[n];
        reg = (reg << 1 & 0xff) ^ (back * 7);
    }
    reg ^= 0xff;
    for (n = 0; n < (format == 'x' ? 4 : 8); n++)
        all[checked + n] = (uint8_t)(reg >> (7 - n) & 1);
    wifi_tx_code(all, count, coded);
    wifi_tx_signal(tx, 0, length);
    if (format == 'x')
        wifi_tx_signal(tx, 0, length);
    for (n = 0; n < 2; n++) {
        wifi_tx_symbol(tx, format == 'x' ? none : coded + 48 * n, 1,
                       format == 'n' || (format == 'c' && n == 1));
        if (format != 'x')
            continue;
        for (c = -28, k = 0; c <= 28; c++) {
            if (!c || c == -21 || c == -7 || c == 7 || c == 21)
                continue;
            /* 13 columns of 4 rows, written along and read down. */
            tx->re[2 + n][c + 28] = coded[52 * n + k / 4 + 13 * (k % 4)]
                                        ? 1 : -1;
            k++;
        }
        for (k = 0; k < 4; k++)
            tx->re[n][k < 2 ? k : k + 53] = k == 3 ? 1 : -1;
    }
    /* Something for the rest of it. */
    for (n = 0; n < 6; n++)
        wifi_tx_symbol(tx, coded, 1, 0);
    return tx;
}

static inline size_t wifi_tx_pairs(const struct wifi_tx *tx) {
    return 320 + 80 * (size_t)tx->symbols;
}

/* The frame at `t` samples from its start, on the annex's scale. */
static inline void wifi_tx_at(const struct wifi_tx *tx, double t, double *re,
                              double *im) {
    static const int short_re[13] = { 1, -1, 1, -1, -1, 1, 0, -1, -1, 1, 1, 1,
                                      1 };
    static const char *known =
        "++--++-+-++++++--++-+-++++0+--++-+-+-----++--+-+-++++";
    double at, c, s, step_c, step_s, next;
    int k, symbol = -1;

    *re = *im = 0.0;
    if (t < 0 || t >= (double)wifi_tx_pairs(tx))
        return;
    if (t < 160)
        at = t;
    else if (t < 320)
        at = t - 192;
    else {
        symbol = (int)((t - 320) / 80);
        at = t - 320 - 80.0 * symbol - 16;
    }
    c = cos(2 * M_PI * -28 * at / 64);
    s = sin(2 * M_PI * -28 * at / 64);
    step_c = cos(2 * M_PI * at / 64);
    step_s = sin(2 * M_PI * at / 64);
    for (k = -28; k <= 28; k++, next = c * step_c - s * step_s,
         s = c * step_s + s * step_c, c = next) {
        double a = 0, b = 0;

        if (t < 160) {
            if (k % 4 == 0 && abs(k) <= 24)
                a = b = short_re[k / 4 + 6] * 1.4719601443879744;
        } else if (t < 320) {
            if (abs(k) <= 26)
                a = known[k + 26] == '+' ? 1 : known[k + 26] == '-' ? -1 : 0;
        } else {
            a = tx->re[symbol][k + 28];
            b = tx->im[symbol][k + 28];
        }
        *re += (a * c - b * s) / 64;
        *im += (a * s + b * c) / 64;
    }
}

static inline uint32_t wifi_tx_random(uint32_t *state) {
    *state = *state * 1664525u + 1013904223u;
    return *state >> 8;
}

static inline double wifi_tx_normal(uint32_t *state) {
    double u = (wifi_tx_random(state) + 1.0) / 16777217.0;
    double v = wifi_tx_random(state) / 16777216.0;

    return sqrt(-2.0 * log(u)) * cos(2 * M_PI * v);
}

/* What is between a sender and the receiver. Zeros are a perfect path. */
struct wifi_tx_path {
    double size;             /* of the signal: its rms, 0 for 100 */
    double offset_hz;
    double clock_ppm;        /* of the sender */
    double snr_db;           /* 0 for no noise */
    int echo_pairs;          /* a second path this much later */
    double echo;             /* and its size against the first */
    uint32_t seed;
};

/* Add the frame to `i`, `q` from `start`. Noise goes over all `count`. */
static inline void wifi_tx_send(const struct wifi_tx *tx,
                                const struct wifi_tx_path *path, float *i,
                                float *q, size_t count, size_t start) {
    double size = path->size ? path->size : 100.0;
    double unit = size / (sqrt(52.0) / 64), pace = 1 + path->clock_ppm * 1e-6;
    size_t n;
    uint32_t seed = path->seed + 1;

    for (n = start; n < count && (n - start) * pace <
                                     wifi_tx_pairs(tx) + path->echo_pairs; n++) {
        double t = (double)(n - start) * pace, re, im, er = 0, ei = 0;
        double turn = 2 * M_PI * path->offset_hz * (double)(n - start) / 20e6;

        wifi_tx_at(tx, t, &re, &im);
        if (path->echo != 0.0)
            wifi_tx_at(tx, t - path->echo_pairs, &er, &ei);
        re = unit * (re + path->echo * ei);
        im = unit * (im - path->echo * er);
        i[n] += (float)(re * cos(turn) - im * sin(turn));
        q[n] += (float)(re * sin(turn) + im * cos(turn));
    }
    if (path->snr_db != 0.0) {
        double rms = size * pow(10, -path->snr_db / 20) / sqrt(2.0);

        for (n = 0; n < count; n++) {
            i[n] += (float)(rms * wifi_tx_normal(&seed));
            q[n] += (float)(rms * wifi_tx_normal(&seed));
        }
    }
}

#endif
