#include "tech/wifi_ofdm.h"

#include <math.h>
#include <string.h>

/*
 * The receiver, in the order a frame is sent: the repeats, the known symbol,
 * the signal field, the data. Clause numbers are 802.11-2020's.
 */

#define FFT 64
#define GUARD 16
#define DATA_CARRIERS 48
/* Service, the longest frame and the tail, rounded up to a symbol. */
#define STEPS_MAX (16 + 8 * (WIFI_PSDU_MAX + 1) + 6 + 216)
#define STATES 64

/* How alike a stretch and the same 16 samples later have to be, over the six
   chunks looked at. A signal as strong as the noise reads 0.5, and noise alone
   about 0.1. */
#define OPENING_CHUNKS 6
#define OPENING_COHERENCE 0.5f
/* Against 8 samples later the repeats cancel, and a narrow carrier does not. */
#define NARROW_COHERENCE 0.6f
/* The repeats are ten, so nine chunks can agree with the next. */
#define CARRIER_CHUNKS 13
/* How well the known symbol has to match, both copies together. Noise reads
   about 0.13, and two equal paths 0.7. */
#define KNOWN_MATCH 0.4f

/* The rate field's four bits, first sent highest (17.3.4.2). */
static const struct rate {
    int kbps, code, bits;             /* bits to a carrier */
    int keep_of, keep;                /* puncturing: all, 3 of 4, 4 of 6 */
} rates[WIFI_OFDM_RATES] = {
    { 6000, 0xd, 1, 2, 2 },  { 9000, 0xf, 1, 6, 4 },
    { 12000, 0x5, 2, 2, 2 }, { 18000, 0x7, 2, 6, 4 },
    { 24000, 0x9, 4, 2, 2 }, { 36000, 0xb, 4, 6, 4 },
    { 48000, 0x1, 6, 4, 3 }, { 54000, 0x3, 6, 6, 4 }
};

/* The known symbol, carriers -26 to 26 (17.3.3). */
static const signed char known[53] = {
    1, 1, -1, -1, 1, 1, -1, 1, -1, 1, 1, 1, 1, 1, 1, -1, -1, 1, 1, -1, 1, -1,
    1, 1, 1, 1, 0, 1, -1, -1, 1, 1, -1, 1, -1, 1, -1, -1, -1, -1, -1, 1, 1, -1,
    -1, 1, -1, 1, -1, 1, 1, 1, 1
};

static const int pilot_at[4] = { -21, -7, 7, 21 };

static struct {
    int ready;
    float cosine[FFT], sine[FFT];     /* exp(-2 pi j n / 64) */
    unsigned char reversed[FFT];
    float known_i[FFT], known_q[FFT]; /* in time, unit energy */
    signed char pilot[127];
    unsigned char data_bin[DATA_CARRIERS];
    unsigned char parity[STATES];     /* the code's two outputs, input 0 */
} table;

/* The register holds the six bits before, newest lowest. Generators 133 and
   171 octal: the input is their highest bit and the oldest their lowest. */
static int code_outputs(int state) {
    int s1 = state & 1, s2 = state >> 1 & 1, s3 = state >> 2 & 1;
    int s5 = state >> 4 & 1, s6 = state >> 5 & 1;

    return (s2 ^ s3 ^ s5 ^ s6) << 1 | (s1 ^ s2 ^ s3 ^ s6);
}

static void fft64(float *re, float *im) {
    int span, k, n;

    for (n = 0; n < FFT; n++) {
        int m = table.reversed[n];
        if (m > n) {
            float r = re[n], j = im[n];
            re[n] = re[m]; im[n] = im[m];
            re[m] = r; im[m] = j;
        }
    }
    for (span = 1; span < FFT; span *= 2)
        for (n = 0; n < FFT; n += 2 * span)
            for (k = 0; k < span; k++) {
                int turn = k * (FFT / 2 / span);
                float c = table.cosine[turn], s = table.sine[turn];
                float r = re[n + k + span] * c - im[n + k + span] * s;
                float j = re[n + k + span] * s + im[n + k + span] * c;

                re[n + k + span] = re[n + k] - r;
                im[n + k + span] = im[n + k] - j;
                re[n + k] += r;
                im[n + k] += j;
            }
}

static int bin_of(int carrier) {
    return (carrier + FFT) % FFT;
}

static void tables(void) {
    float scale;
    int n, k, state = 0x7f, at = 0;

    if (table.ready)
        return;
    for (n = 0; n < FFT; n++) {
        table.cosine[n] = (float)cos(2.0 * M_PI * n / FFT);
        table.sine[n] = (float)-sin(2.0 * M_PI * n / FFT);
        for (k = 0; k < 6; k++)
            if (n & 1 << k)
                table.reversed[n] |= (unsigned char)(0x20 >> k);
    }
    /* An inverse transform is the forward one of the conjugate, conjugated,
       and the known symbol is real. */
    for (k = -26; k <= 26; k++)
        table.known_i[bin_of(k)] = known[k + 26];
    fft64(table.known_i, table.known_q);
    scale = 1.0f / sqrtf(52.0f * FFT);
    for (n = 0; n < FFT; n++) {
        table.known_i[n] *= scale;
        table.known_q[n] *= -scale;
    }
    /* The scrambler's own sequence from all ones (17.3.5.10). */
    for (n = 0; n < 127; n++) {
        int bit = (state >> 6 ^ state >> 3) & 1;
        state = (state << 1 | bit) & 0x7f;
        table.pilot[n] = bit ? -1 : 1;
    }
    for (k = -26; k <= 26; k++)
        if (k != 0 && k != -21 && k != -7 && k != 7 && k != 21)
            table.data_bin[at++] = (unsigned char)bin_of(k);
    for (n = 0; n < STATES; n++)
        table.parity[n] = (unsigned char)code_outputs(n);
    table.ready = 1;
}

int wifi_ofdm_rate_kbps(int index) {
    return index >= 0 && index < WIFI_OFDM_RATES ? rates[index].kbps : 0;
}

/* ---- Finding one ---- */

void wifi_ofdm_chunks(const float *i, const float *q, size_t count,
                      struct wifi_ofdm_chunk *out) {
    size_t c;
    int n;

    /* Products first and sums after, in lanes, so that the compiler may do
       several at once: it may not reorder a running float sum. */
    for (c = 0; c < count; c++, i += WIFI_CHUNK_PAIRS, q += WIFI_CHUNK_PAIRS) {
        float re[16], im[16], hr[16], hi[16], e[16];
        float sum[5][4] = { { 0 } };

        for (n = 0; n < 16; n++) {
            re[n] = i[n] * i[n + 16] + q[n] * q[n + 16];
            im[n] = i[n] * q[n + 16] - q[n] * i[n + 16];
            hr[n] = i[n] * i[n + 8] + q[n] * q[n + 8];
            hi[n] = i[n] * q[n + 8] - q[n] * i[n + 8];
            e[n] = i[n] * i[n] + q[n] * q[n];
        }
        for (n = 0; n < 16; n++) {
            sum[0][n & 3] += re[n];
            sum[1][n & 3] += im[n];
            sum[2][n & 3] += hr[n];
            sum[3][n & 3] += hi[n];
            sum[4][n & 3] += e[n];
        }
        for (n = 0; n < 5; n++)
            sum[n][0] += sum[n][1] + sum[n][2] + sum[n][3];
        out[c].re = sum[0][0];
        out[c].im = sum[1][0];
        out[c].half = sqrtf(sum[2][0] * sum[2][0] + sum[3][0] * sum[3][0]);
        out[c].energy = sum[4][0];
    }
}

static int chunks_repeat(const struct wifi_ofdm_chunk *c, int count) {
    float re = 0, im = 0, energy = 0;
    int n;

    for (n = 0; n < count; n++) {
        re += c[n].re;
        im += c[n].im;
        energy += 0.5f * (c[n].energy + c[n + 1].energy);
    }
    return re * re + im * im >
           OPENING_COHERENCE * OPENING_COHERENCE * energy * energy;
}

int wifi_ofdm_opens(const struct wifi_ofdm_chunk *c, int *skip) {
    float half = 0, energy = 0;
    int n;

    *skip = 1;
    if (!chunks_repeat(c, OPENING_CHUNKS))
        return 0;
    /* A narrow signal that stays is settled for as long as it was looked at. */
    for (n = 1; n < WIFI_OFDM_OPENING - 1 && chunks_repeat(c + n, 1); n++)
        ;
    if (n >= CARRIER_CHUNKS) {
        *skip = n - OPENING_CHUNKS;
        return 0;
    }
    /* In the middle of what was found, where a frame is all repeats. */
    for (n = 2; n < OPENING_CHUNKS; n++) {
        half += c[n].half;
        energy += c[n].energy;
    }
    return half < NARROW_COHERENCE * energy;
}

/* ---- The samples of one frame, turned to its own frequency ---- */

struct frame {
    const float *i, *q;
    size_t count;
    size_t known_at;         /* the first copy of the known symbol */
    double turn;             /* radians a sample */
    float hr[FFT], hi[FFT];  /* the channel, 0 where nothing is sent */
    float noise;             /* in one carrier of one symbol */
    double phase, drift;     /* of the pilots, beyond `turn` */
    double slope;            /* radians a carrier: the sample clocks part */
    long slipped;            /* whole samples that made */
};

/* 64 samples from `at`, turned, and transformed. */
static void symbol_at(const struct frame *f, size_t at, float *re, float *im) {
    double angle = -f->turn * (double)(at - f->known_at);
    double step_c = cos(-f->turn), step_s = sin(-f->turn);
    double c = cos(angle), s = sin(angle);
    int n;

    for (n = 0; n < FFT; n++) {
        double next = c * step_c - s * step_s;

        re[n] = (float)(f->i[at + n] * c - f->q[at + n] * s);
        im[n] = (float)(f->i[at + n] * s + f->q[at + n] * c);
        s = c * step_s + s * step_c;
        c = next;
    }
    fft64(re, im);
}

/* The coarse offset, from the repeats: 16 samples apart, so up to 625 kHz. */
static double coarse_turn(const float *i, const float *q) {
    double re = 0, im = 0;
    int n;

    for (n = 0; n < 96; n++) {
        re += i[n] * i[n + 16] + q[n] * q[n + 16];
        im += i[n] * q[n + 16] - q[n] * i[n + 16];
    }
    return atan2(im, re) / 16.0;
}

#define KNOWN_FROM 140       /* of `from`: the repeats may start 4 chunks on */
#define KNOWN_LAGS 160
#define KNOWN_SPAN (KNOWN_LAGS + 2 * FFT)
/* How far into the guard to start, for the first path and the clock's drift. */
#define GUARD_MARGIN 4

/* Where the known symbol is. Returns 0 when it is not there. */
static int find_known(struct frame *f, size_t from) {
    static float i[KNOWN_SPAN], q[KNOWN_SPAN];
    float power[KNOWN_LAGS + FFT], score, best = 0.0f;
    float energy = 0.0f;
    double c = 1.0, s = 0.0, step_c = cos(-f->turn), step_s = sin(-f->turn);
    int n, lag, at = -1;

    for (n = 0; n < KNOWN_SPAN; n++) {
        double next = c * step_c - s * step_s;
        float a = f->i[from + KNOWN_FROM + n], b = f->q[from + KNOWN_FROM + n];

        i[n] = (float)(a * c - b * s);
        q[n] = (float)(a * s + b * c);
        s = c * step_s + s * step_c;
        c = next;
    }
    for (lag = 0; lag < KNOWN_LAGS + FFT; lag++) {
        float re[4] = { 0 }, im[4] = { 0 };
        int lane;

        for (n = 0; n < FFT; n += 4)
            for (lane = 0; lane < 4; lane++) {
                float a = i[lag + n + lane], b = q[lag + n + lane];
                float u = table.known_i[n + lane], v = table.known_q[n + lane];

                re[lane] += a * u + b * v;
                im[lane] += b * u - a * v;
            }
        re[0] += re[1] + re[2] + re[3];
        im[0] += im[1] + im[2] + im[3];
        power[lag] = sqrtf(re[0] * re[0] + im[0] * im[0]);
    }
    for (n = 0; n < 2 * FFT; n++)
        energy += i[n] * i[n] + q[n] * q[n];
    for (lag = 0; lag < KNOWN_LAGS; lag++) {
        score = (power[lag] + power[lag + FFT]) / sqrtf(2.0f * energy + 1e-20f);
        if (score > best) {
            best = score;
            at = lag;
        }
        n = lag + 2 * FFT;
        energy += i[n] * i[n] + q[n] * q[n] - i[lag] * i[lag] - q[lag] * q[lag];
    }
    if (best < KNOWN_MATCH)
        return 0;
    /* An earlier path counts when it is within 10 dB of the strongest. */
    best = power[at] + power[at + FFT];
    for (lag = at > 12 ? at - 12 : 0; lag < at; lag++)
        if (power[lag] + power[lag + FFT] > 0.32f * best)
            break;
    f->known_at = from + KNOWN_FROM + (size_t)lag - GUARD_MARGIN;
    return 1;
}

/* The offset again, from the two copies, then the channel and the noise. */
static void learn_channel(struct frame *f, struct wifi_phy_frame *out) {
    float ar[FFT], ai[FFT], br[FFT], bi[FFT];
    const float *i = f->i + f->known_at, *q = f->q + f->known_at;
    double re = 0, im = 0, turn, signal = 0, noise = 0;
    int n, k;

    for (n = 0; n < FFT; n++) {
        re += i[n] * i[n + FFT] + q[n] * q[n + FFT];
        im += i[n] * q[n + FFT] - q[n] * i[n + FFT];
    }
    /* A multiple of a whole turn in 64 samples is the coarse one's to say. */
    turn = atan2(im, re) / FFT;
    turn += 2.0 * M_PI / FFT * rint((f->turn - turn) * FFT / (2.0 * M_PI));
    f->turn = turn;
    symbol_at(f, f->known_at, ar, ai);
    symbol_at(f, f->known_at + FFT, br, bi);
    memset(f->hr, 0, sizeof(f->hr));
    memset(f->hi, 0, sizeof(f->hi));
    for (k = -26; k <= 26; k++) {
        int b = bin_of(k);
        float sign = 0.5f * known[k + 26];

        if (!k)
            continue;
        f->hr[b] = (ar[b] + br[b]) * sign;
        f->hi[b] = (ai[b] + bi[b]) * sign;
        signal += f->hr[b] * f->hr[b] + f->hi[b] * f->hi[b];
        noise += ((ar[b] - br[b]) * (ar[b] - br[b]) +
                  (ai[b] - bi[b]) * (ai[b] - bi[b])) * 0.5;
    }
    /* The mean of two copies still has half of one's noise in it. */
    signal -= 0.5 * noise;
    f->noise = (float)(noise / WIFI_CARRIERS) + 1e-20f;
    out->snr_db = (float)(10.0 * log10(signal > 0.01 * noise
                                           ? signal / (noise + 1e-20) : 0.01));
    out->offset_hz = turn * WIFI_RATE_HZ / (2.0 * M_PI);
}

static void trace_channel(const struct frame *f, struct wifi_trace *t) {
    float mean = 1e-20f;
    int k, at = 0;

    t->carriers = WIFI_CARRIERS;
    for (k = 0; k < FFT; k++)
        mean += (f->hr[k] * f->hr[k] + f->hi[k] * f->hi[k]) / WIFI_CARRIERS;
    for (k = -26; k <= 26; k++) {
        int b = bin_of(k);

        if (k)
            t->channel_db[at++] =
                10.0f * log10f((f->hr[b] * f->hr[b] + f->hi[b] * f->hi[b]) /
                                   mean + 1e-6f);
    }
}

/*
 * Symbol `index` after the known one, 0 being the signal field. What comes out
 * is the received carrier times the channel's conjugate, so its size is the
 * point sent times |h|^2. Returns 0 when it runs past the samples.
 */
static size_t symbol_start(const struct frame *f, int index) {
    return f->known_at + 2 * FFT + (size_t)index * WIFI_SYMBOL_PAIRS + GUARD +
           (size_t)f->slipped;
}

static int take_symbol(struct frame *f, int index, float *re, float *im) {
    size_t at = symbol_start(f, index);
    double slope = 0.0, weight = 0.0, sum_r = 0.0, sum_i = 0.0, error;
    double c, s, step_c, step_s;
    double pr[4], pi[4];
    int k, p;

    if (at + FFT > f->count)
        return 0;
    symbol_at(f, at, re, im);
    f->phase += f->drift;
    for (p = 0; p < 4; p++) {
        int b = bin_of(pilot_at[p]);
        int sign = table.pilot[index % 127] * (p == 3 ? -1 : 1);
        double angle = -(f->phase + f->slope * pilot_at[p]);
        double r = sign * (re[b] * f->hr[b] + im[b] * f->hi[b]);
        double j = sign * (im[b] * f->hr[b] - re[b] * f->hi[b]);

        pr[p] = r * cos(angle) - j * sin(angle);
        pi[p] = r * sin(angle) + j * cos(angle);
        sum_r += pr[p];
        sum_i += pi[p];
    }
    error = atan2(sum_i, sum_r);
    f->phase += error;
    f->drift += 0.1 * error;
    c = cos(-(f->phase - 28 * f->slope));
    s = sin(-(f->phase - 28 * f->slope));
    step_c = cos(-f->slope);
    step_s = sin(-f->slope);
    for (k = -28; k <= 28; k++) {
        int b = bin_of(k);
        float r = re[b] * f->hr[b] + im[b] * f->hi[b];
        float j = im[b] * f->hr[b] - re[b] * f->hi[b];
        double next = c * step_c - s * step_s;

        re[b] = (float)(r * c - j * s);
        im[b] = (float)(r * s + j * c);
        s = c * step_s + s * step_c;
        c = next;
    }
    /* The outer pilots against the inner, for the clock. */
    for (p = 0; p < 4; p++) {
        double r = pr[p] * cos(error) + pi[p] * sin(error);
        double j = pi[p] * cos(error) - pr[p] * sin(error);
        double size = sqrt(r * r + j * j);

        slope += size * pilot_at[p] * atan2(j, r);
        weight += size * pilot_at[p] * pilot_at[p];
    }
    if (weight > 0.0)
        f->slope += 0.1 * slope / weight;
    /* A sample late is 2 pi / 64 more a carrier. */
    if (fabs(f->slope) > 1.2 * M_PI / FFT) {
        int by = f->slope > 0.0 ? -1 : 1;

        f->slipped += by;
        f->slope += by * 2.0 * M_PI / FFT;
    }
    return 1;
}

/* ---- Bits ---- */

static float soft[STEPS_MAX * 2];
static signed char coded[STEPS_MAX * 2];
static signed char chosen[STEPS_MAX][STATES];
static uint8_t decided[STEPS_MAX];

/* One symbol's soft bits, as sent, onto `out`: positive is a one. */
static void soft_bits(const struct frame *f, const float *re, const float *im,
                      int bits, float *out) {
    static const float level[7] = { 0, 1.0f, 0.70710678f, 0, 0.31622777f, 0,
                                    0.15430335f };
    int total = DATA_CARRIERS * bits, s = bits > 1 ? bits / 2 : 1;
    float by_carrier[DATA_CARRIERS * 6];
    float unit = level[bits];
    int n, k;

    for (n = 0; n < DATA_CARRIERS; n++) {
        int b = table.data_bin[n];
        float gain = f->hr[b] * f->hr[b] + f->hi[b] * f->hi[b];
        float *to = by_carrier + n * bits;
        float axis[2] = { re[b], im[b] };
        float d = gain * unit;       /* the nearest point's distance from 0 */
        int a, half = bits > 1 ? bits / 2 : 1;

        for (a = 0; a < (bits > 1 ? 2 : 1); a++, to += half) {
            to[0] = axis[a] * unit;
            if (half == 2)
                to[1] = (2.0f * d - fabsf(axis[a])) * unit;
            if (half == 3) {
                to[1] = (4.0f * d - fabsf(axis[a])) * unit;
                to[2] = (2.0f * d - fabsf(fabsf(axis[a]) - 4.0f * d)) * unit;
            }
        }
    }
    /* 17.3.5.7, read the other way. */
    for (k = 0; k < total; k++) {
        int i = total / 16 * (k % 16) + k / 16;
        int j = s * (i / s) + (i + total - 16 * i / total) % s;

        out[k] = by_carrier[j];
    }
}

/* `count` soft values to seven bits, against their own average size. */
static void harden(const float *from, int count, signed char *to) {
    double sum = 0.0;
    float scale;
    int n;

    for (n = 0; n < count; n++)
        sum += fabsf(from[n]);
    scale = sum > 0.0 ? (float)(12.0 * count / sum) : 0.0f;
    for (n = 0; n < count; n++) {
        float v = from[n] * scale;

        to[n] = (signed char)(v > 48.0f ? 48 : v < -48.0f ? -48 : lrintf(v));
    }
}

/*
 * The likeliest input to the rate-1/2 code, `steps` of it, from state 0 to
 * `end`, or to any state when that is negative.
 */
static void viterbi(const signed char *in, int steps, int end, uint8_t *out) {
    static short score[STATES];
    short low[STATES / 2], high[STATES / 2];
    short sign[2][STATES / 2];
    int n, s, best;

    for (s = 0; s < STATES / 2; s++) {
        sign[0][s] = table.parity[s] & 2 ? 1 : -1;
        sign[1][s] = table.parity[s] & 1 ? 1 : -1;
    }
    for (s = 0; s < STATES; s++)
        score[s] = s ? -8192 : 0;
    for (n = 0; n < steps; n++) {
        short a = in[2 * n], b = in[2 * n + 1];
        signed char *pick = chosen[n];
        signed char low_pick[STATES / 2], high_pick[STATES / 2];

        /* From s and from s + 32, both to 2s and 2s + 1. The generators take
           both ends of the register, so one branch is the other's opposite. */
        for (s = 0; s < STATES / 2; s++) {
            short gain = (short)(sign[0][s] * a + sign[1][s] * b);
            short p = score[s], r = score[s + STATES / 2];
            short p0 = (short)(p + gain), r0 = (short)(r - gain);
            short p1 = (short)(p - gain), r1 = (short)(r + gain);

            low[s] = p0 > r0 ? p0 : r0;
            high[s] = p1 > r1 ? p1 : r1;
            low_pick[s] = (signed char)(r0 > p0);
            high_pick[s] = (signed char)(r1 > p1);
        }
        for (s = 0; s < STATES / 2; s++) {
            score[2 * s] = low[s];
            score[2 * s + 1] = high[s];
            pick[2 * s] = low_pick[s];
            pick[2 * s + 1] = high_pick[s];
        }
        if (n % 64 == 63) {
            short most = score[0];

            for (s = 1; s < STATES; s++)
                most = score[s] > most ? score[s] : most;
            for (s = 0; s < STATES; s++)
                score[s] = (short)(score[s] - most < -16000
                                       ? -16000 : score[s] - most);
        }
    }
    best = end;
    if (best < 0)
        for (best = 0, s = 1; s < STATES; s++)
            if (score[s] > score[best])
                best = s;
    for (n = steps - 1; n >= 0; n--) {
        out[n] = (uint8_t)(best & 1);
        best = best >> 1 | chosen[n][best] << 5;
    }
}

/* A field of its own code word: `symbols` of BPSK, 24 bits each. `across`
   says which symbols are sent a quarter turn round. */
static void read_field(struct frame *f, float re[][FFT], float im[][FFT],
                       int symbols, unsigned across, uint8_t *bits) {
    float field[2 * DATA_CARRIERS];
    signed char hard[2 * DATA_CARRIERS];
    int n;

    for (n = 0; n < symbols; n++)
        soft_bits(f, across >> n & 1 ? im[n] : re[n], im[n], 1,
                  field + n * DATA_CARRIERS);
    harden(field, symbols * DATA_CARRIERS, hard);
    viterbi(hard, symbols * DATA_CARRIERS / 2, 0, bits);
}

static unsigned bits_low_first(const uint8_t *bits, int count) {
    unsigned value = 0;
    int n;

    for (n = 0; n < count; n++)
        value |= (unsigned)bits[n] << n;
    return value;
}

/* 17.3.4. Returns the rate's index, or -1 when this is not a signal field. */
static int read_signal(const uint8_t *bits, int *length) {
    int n, code = 0, parity = 0;

    for (n = 0; n < 18; n++)
        parity ^= bits[n];
    if (parity || bits[4] || bits_low_first(bits + 18, 6))
        return -1;
    for (n = 0; n < 4; n++)
        code = code << 1 | bits[n];
    *length = (int)bits_low_first(bits + 5, 12);
    for (n = 0; n < WIFI_OFDM_RATES && *length; n++)
        if (rates[n].code == code)
            return n;
    return -1;
}

unsigned wifi_signal_crc8(const uint8_t *bits, int count) {
    unsigned reg = 0xff;
    int n;

    for (n = 0; n < count; n++) {
        unsigned back = (reg >> 7 ^ bits[n]) & 1;

        reg = (reg << 1 & 0xff) ^ (back ? 0x07 : 0);
    }
    return ~reg & 0xff;
}

/* ---- Newer formats ---- */

/* How much of a symbol is across and how much along, over its data. */
static float acrossness(const float *re, const float *im) {
    float along = 1e-20f, across = 0;
    int n;

    for (n = 0; n < DATA_CARRIERS; n++) {
        int b = table.data_bin[n];

        along += fabsf(re[b]);
        across += fabsf(im[b]);
    }
    return across / (along + across);
}

static int crc8_passes(const uint8_t *bits) {
    unsigned want = 0;
    int n;

    for (n = 0; n < 8; n++)
        want = want << 1 | bits[34 + n];
    return wifi_signal_crc8(bits, 34) == want &&
           !bits_low_first(bits + 42, 6);
}

/*
 * 802.11ax's own signal field (27.3.11.7): two symbols on 52 carriers, 26 bits
 * each, interleaved 13 by 4. The channel at the four outer carriers comes from
 * the signal field and its repeat, which send known values there.
 */
static int read_ax(float re[][FFT], uint8_t *bits) {
    float field[104];
    signed char hard[104];
    unsigned want = 0;
    int n, k;

    for (n = 0; n < 2; n++) {
        float by_carrier[52];
        int at = 0;

        for (k = -28; k <= 28; k++)
            if (k && k != -21 && k != -7 && k != 7 && k != 21)
                by_carrier[at++] = re[n][bin_of(k)];
        for (k = 0; k < 52; k++)
            field[n * 52 + k] = by_carrier[4 * (k % 13) + k / 13];
    }
    harden(field, 104, hard);
    viterbi(hard, 52, 0, bits);
    for (n = 0; n < 4; n++)
        want = want << 1 | bits[42 + n];
    return wifi_signal_crc8(bits, 42) >> 4 == want &&
           !bits_low_first(bits + 46, 6);
}

/* Learn the four outer carriers' channel from the signal field and its
   repeat, which were taken with nothing known there. */
static void learn_edges(struct frame *f) {
    static const int edge[4] = { -28, -27, 27, 28 };
    static const float sent[4] = { -1, -1, -1, 1 };
    float re[FFT], im[FFT];
    int n, e;

    for (n = 0; n < 2; n++) {
        symbol_at(f, symbol_start(f, n), re, im);
        for (e = 0; e < 4; e++) {
            int b = bin_of(edge[e]);
            double angle = -(f->phase + f->slope * edge[e]);
            float c = (float)cos(angle), s = (float)sin(angle);

            f->hr[b] += 0.5f * sent[e] * (re[b] * c - im[b] * s);
            f->hi[b] += 0.5f * sent[e] * (re[b] * s + im[b] * c);
        }
    }
}

/* The sign of each data carrier the same in both, for a symbol sent twice. */
static int repeats(const float *a, const float *b) {
    int n, same = 0;

    for (n = 0; n < DATA_CARRIERS; n++)
        same += (a[table.data_bin[n]] > 0) == (b[table.data_bin[n]] > 0);
    return same >= 42;
}

/*
 * Whether the three symbols after a signal field of 6 Mb/s are a newer
 * format's. Returns 1 with the frame filled in, 0 when it is an ordinary
 * frame, and -1 when the samples are not all here.
 */
static int newer(const struct frame *read, const float *signal_re, int length,
                 struct wifi_phy_frame *out) {
    struct frame f = *read;
    float re[3][FFT], im[3][FFT];
    uint8_t bits[78];
    float turned[2];
    int n;

    if (symbol_start(&f, 3) + FFT > f.count)
        return -1;
    for (n = 0; n < 2; n++) {
        take_symbol(&f, 1 + n, re[n], im[n]);
        turned[n] = acrossness(re[n], im[n]);
    }
    out->rate_kbps = 0;
    out->length = 0;
    if (turned[1] > 0.5f) {
        int n_format = turned[0] > 0.5f;

        read_field(&f, re, im, 2, n_format ? 3u : 2u, bits);
        if (!crc8_passes(bits))
            return 0;
        if (n_format) {
            out->format = WIFI_FORMAT_N;
            out->length = (int)bits_low_first(bits + 8, 16);
            out->width_mhz = bits[7] ? 40 : 20;
        } else {
            out->format = WIFI_FORMAT_AC;
            out->width_mhz = 20 << bits_low_first(bits, 2);
        }
        return 1;
    }
    if (length % 3 == 0 || !repeats(signal_re, re[0]))
        return 0;
    f = *read;
    learn_edges(&f);
    for (n = 0; n < 3; n++)
        take_symbol(&f, 1 + n, re[n], im[n]);
    if (!read_ax(re + 1, bits))
        return 0;
    out->format = WIFI_FORMAT_AX;
    /* One user says it in two bits, and several in three, where anything past
       the third is 160 with a hole in it. */
    n = length % 3 == 1 ? (int)bits_low_first(bits + 19, 2)
                        : (int)bits_low_first(bits + 15, 3);
    out->width_mhz = n < 3 ? 20 << n : 160;
    return 1;
}

/* ---- The data ---- */

static void trace_points(const struct frame *f, const float *re,
                         const float *im, struct wifi_trace *t) {
    int n;

    for (n = 0; n < DATA_CARRIERS && t->points < WIFI_TRACE_POINTS; n++) {
        int b = table.data_bin[n];
        float gain = f->hr[b] * f->hr[b] + f->hi[b] * f->hi[b] + 1e-20f;

        t->point_i[t->points] = re[b] / gain;
        t->point_q[t->points++] = im[b] / gain;
    }
}

/* Put zeros back where the sender left bits out (17.3.5.6). */
static void depuncture(const struct rate *rate, const signed char *in,
                       int steps, signed char *out) {
    int n, at = 0;

    for (n = 0; n < 2 * steps; n++) {
        int k = n % rate->keep_of;
        int sent = rate->keep_of == 2 || (rate->keep_of == 4 ? k != 3
                                                             : k < 3 || k == 5);

        out[n] = sent ? in[at++] : 0;
    }
}

/* The bits without the scrambling. The first seven were zeros, so what was
   received there is the scrambler's own register. */
static void octets_of(const uint8_t *bits, int length, uint8_t *out) {
    int state = 0, n, k;

    for (n = 0; n < 7; n++)
        state = state << 1 | bits[n];
    for (n = 7; n < 16; n++)
        state = (state << 1 | ((state >> 6 ^ state >> 3) & 1)) & 0x7f;
    for (k = 0; k < length; k++) {
        out[k] = 0;
        for (n = 0; n < 8; n++) {
            int next = (state >> 6 ^ state >> 3) & 1;

            state = (state << 1 | next) & 0x7f;
            out[k] |= (uint8_t)((bits[16 + 8 * k + n] ^ next) << n);
        }
    }
}

static int read_data(struct frame *f, const struct rate *rate, int symbols,
                     struct wifi_phy_frame *out) {
    static signed char hard[STEPS_MAX * 2];
    float re[FFT], im[FFT];
    int in_symbol = DATA_CARRIERS * rate->bits;
    int steps = symbols * in_symbol * rate->keep_of / rate->keep / 2;
    int n;

    for (n = 0; n < symbols; n++) {
        if (!take_symbol(f, 1 + n, re, im))
            return 0;
        soft_bits(f, re, im, rate->bits, soft + n * in_symbol);
        trace_points(f, re, im, &out->trace);
    }
    harden(soft, symbols * in_symbol, hard);
    depuncture(rate, hard, steps, coded);
    /* The tail puts the code back at 0 and only padding follows it. */
    viterbi(coded, 16 + 8 * out->length + 6, 0, decided);
    octets_of(decided, out->length, out->octets);
    return 1;
}

enum wifi_phy_result wifi_ofdm_read(const float *i, const float *q,
                                     size_t count, size_t from,
                                     struct wifi_phy_frame *out) {
    struct frame f;
    float re[1][FFT], im[1][FFT];
    uint8_t bits[24];
    const struct rate *rate;
    int index, symbols, got, n;
    size_t opening = from + KNOWN_FROM + KNOWN_SPAN + 2 * WIFI_SYMBOL_PAIRS;

    tables();
    if (opening > count) {
        out->need = opening;
        return WIFI_PHY_MORE;
    }
    memset(&f, 0, sizeof(f));
    f.i = i;
    f.q = q;
    f.count = count;
    f.known_at = from;
    f.turn = coarse_turn(i + from + 32, q + from + 32);
    if (!find_known(&f, from))
        return WIFI_PHY_NOTHING;
    out->start = f.known_at + GUARD_MARGIN >= 192
                     ? f.known_at + GUARD_MARGIN - 192 : 0;
    out->end = f.known_at + 2 * FFT;
    out->format = WIFI_FORMAT_AG;
    out->width_mhz = 20;
    out->rate_kbps = out->length = 0;
    out->trace.points = out->trace.bits_per_point = 0;
    learn_channel(&f, out);
    trace_channel(&f, &out->trace);
    out->power = 0.0f;
    for (n = 0; n < 2 * FFT; n++)
        out->power += (i[f.known_at + n] * i[f.known_at + n] +
                       q[f.known_at + n] * q[f.known_at + n]) / (2 * FFT);
    take_symbol(&f, 0, re[0], im[0]);
    read_field(&f, re, im, 1, 0, bits);
    index = read_signal(bits, &out->length);
    if (index < 0)
        return WIFI_PHY_BAD_SIGNAL;
    rate = &rates[index];
    n = DATA_CARRIERS * rate->bits * rate->keep_of / rate->keep / 2;
    symbols = (16 + 8 * out->length + 6 + n - 1) / n;
    out->end = out->start + 320 + (size_t)(symbols + 1) * WIFI_SYMBOL_PAIRS;
    if (index == 0) {
        int length = out->length;

        got = newer(&f, re[0], length, out);
        if (got > 0)
            return WIFI_PHY_UNREAD;
        out->length = length;
        if (got < 0) {
            out->need = symbol_start(&f, 3) + FFT;
            if (out->end < out->need)
                out->need = out->end;
            if (out->need > count)
                return WIFI_PHY_MORE;
        }
    }
    out->format = WIFI_FORMAT_AG;
    out->rate_kbps = rate->kbps;
    out->trace.bits_per_point = rate->bits;
    /* A sample of the last guard may be wanted when the clocks part. */
    out->need = out->end + 8;
    if (out->need > count)
        return WIFI_PHY_MORE;
    return read_data(&f, rate, symbols, out) ? WIFI_PHY_OCTETS
                                             : WIFI_PHY_BAD_SIGNAL;
}
