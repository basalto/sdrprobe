#include "tech/wifi_dsss.h"

#include <math.h>
#include <string.h>

#define BIT 20               /* samples to a microsecond */
#define CHIPS 11

/* The share of the energy in the code. A signal as strong as the noise over
   20 MHz reads a half, and noise one in twenty. */
#define OPENING_SHARE 0.3f

/* Bits looked at for the preamble's end: its 128, what ends it, and a few for
   the descrambler to settle. */
#define PREAMBLE_BITS 168
/* What ends the two preambles, in the order sent, first bit highest. */
#define LONG_END 0x05cfu
#define SHORT_END 0xf3a0u
#define HEADER_BITS 48

#define BARKER { 1, -1, 1, 1, -1, 1, 1, 1, -1, -1, -1 }

static struct {
    int ready;
    float between[CHIPS][8];         /* a sample a part of the way along */
    float code[BIT];         /* one bit's samples, unit energy */
    float cck_i[2][256][8], cck_q[2][256][8];    /* at 5.5 and 11 Mb/s */
} table;

static void tables(void) {
    static const signed char barker[CHIPS] = BARKER;
    double energy = 0.0;
    int n, k, c, fast;

    if (table.ready)
        return;
    /* The code as square chips, with what 20 MS/s cannot carry left out. */
    for (n = 0; n < BIT; n++) {
        double sum = 0.0;

        for (k = 0; k < BIT / 2; k++) {
            double re = 0.0, im = 0.0, wide = M_PI * k / CHIPS;
            double turn = 2.0 * M_PI * k * n / BIT;

            for (c = 0; c < CHIPS; c++) {
                double at = 2.0 * M_PI * k * (c + 0.5) / CHIPS;

                re += barker[c] * cos(at);
                im -= barker[c] * sin(at);
            }
            sum += (k ? 2.0 * sin(wide) / wide : 1.0) *
                   (re * cos(turn) - im * sin(turn));
        }
        table.code[n] = (float)sum;
        energy += sum * sum;
    }
    for (n = 0; n < BIT; n++)
        table.code[n] /= (float)sqrt(energy);
    /* 16.3.6.5 and 16.3.6.6: the two bits for the first phase are left out. */
    for (fast = 0; fast < 2; fast++)
        for (n = 0; n < (fast ? 64 : 4); n++) {
            static const int which[8] = { 7, 6, 5, 4, 3, 2, 1, 0 };
            double two, three, four;

            if (fast) {
                two = ((n & 1) * 2 + (n >> 1 & 1)) * M_PI / 2;
                three = ((n >> 2 & 1) * 2 + (n >> 3 & 1)) * M_PI / 2;
                four = ((n >> 4 & 1) * 2 + (n >> 5 & 1)) * M_PI / 2;
            } else {
                two = (n & 1) * M_PI + M_PI / 2;
                three = 0;
                four = (n >> 1 & 1) * M_PI;
            }
            for (c = 0; c < 8; c++) {
                int in = which[c];
                double phase = (in & 1 ? two : 0) + (in & 2 ? three : 0) +
                               (in & 4 ? four : 0) +
                               (c == 3 || c == 6 ? M_PI : 0);

                table.cck_i[fast][n][c] = (float)cos(phase);
                table.cck_q[fast][n][c] = (float)sin(phase);
            }
        }
    for (n = 0; n < CHIPS; n++) {
        double whole = 0.0;

        for (k = 0; k < 8; k++) {
            double x = k - 3 - (double)n / CHIPS, w = cos(M_PI * x / 9.0);

            table.between[n][k] = (float)(w * w *
                (fabs(x) < 1e-9 ? 1.0 : sin(M_PI * x) / (M_PI * x)));
            whole += table.between[n][k];
        }
        for (k = 0; k < 8; k++)
            table.between[n][k] /= (float)whole;
    }
    table.ready = 1;
}

void wifi_dsss_codes(const float *i, const float *q, size_t count,
                     struct wifi_code *out) {
    float re[BIT * WIFI_CODE_BITS], im[BIT * WIFI_CODE_BITS];
    size_t c;
    int n, k;

    tables();
    for (c = 0; c < count; c++, i += WIFI_CODE_PAIRS, q += WIFI_CODE_PAIRS) {
        float sum[BIT] = { 0 }, energy[4] = { 0 };

        memset(re, 0, sizeof(re));
        memset(im, 0, sizeof(im));
        for (k = 0; k < BIT; k++) {
            float t = table.code[k];

            for (n = 0; n < BIT * WIFI_CODE_BITS; n++) {
                re[n] += i[n + k] * t;
                im[n] += q[n + k] * t;
            }
        }
        for (k = 0; k < WIFI_CODE_BITS; k++)
            for (n = 0; n < BIT; n++)
                sum[n] += re[BIT * k + n] * re[BIT * k + n] +
                          im[BIT * k + n] * im[BIT * k + n];
        for (n = 0; n < BIT * WIFI_CODE_BITS; n++)
            energy[n & 3] += i[n] * i[n] + q[n] * q[n];
        out[c].phase = 0;
        for (n = 1; n < BIT; n++)
            if (sum[n] > sum[out[c].phase])
                out[c].phase = n;
        out[c].share = sum[out[c].phase] /
                       (energy[0] + energy[1] + energy[2] + energy[3] + 1e-20f);
    }
}

int wifi_dsss_opens(const struct wifi_code *code) {
    return code->share > OPENING_SHARE;
}

/* ---- One frame ---- */

struct point {
    float re, im;
};

struct frame {
    const float *i, *q;
    size_t count;
    double at;               /* where the next bit begins */
    double turn;             /* radians a bit */
    struct point last;       /* the bit before */
    struct point differs;    /* and it against the one before that */
    int state;               /* of the scrambler, newest lowest */
    float early, late, prompt;       /* energy around where bits are taken */
    int since;               /* bits since the clock was looked at */
    /* Every bit's code of the preamble and the header, and the quarter turn
       it was sent at. */
    struct point points[PREAMBLE_BITS + HEADER_BITS + 1];
    unsigned char phases[PREAMBLE_BITS + HEADER_BITS + 1];
    int bits;
};

static struct point code_at(const struct frame *f, size_t at) {
    struct point p = { 0, 0 };
    const float *i = f->i + at, *q = f->q + at;
    int n;

    for (n = 0; n < BIT; n++) {
        p.re += i[n] * table.code[n];
        p.im += q[n] * table.code[n];
    }
    return p;
}

static float size2(struct point p) {
    return p.re * p.re + p.im * p.im;
}

/* This bit against the one before, turned back by the offset. */
static struct point against(const struct frame *f, struct point p) {
    float re = p.re * f->last.re + p.im * f->last.im;
    float im = p.im * f->last.re - p.re * f->last.im;
    float c = cosf((float)f->turn), s = sinf((float)f->turn);
    struct point out = { re * c + im * s, im * c - re * s };

    return out;
}

/* One bit's code, and on to the next, keeping up with the sender's clock. */
#define CLOCK_BITS 32
static struct point next_code(struct frame *f) {
    size_t at = (size_t)lrint(f->at);
    struct point p, d;

    /* A clock that ran away ends at the end of what there is. */
    if (at > f->count - BIT - 1)
        at = f->count - BIT - 1;
    p = code_at(f, at);
    f->early += size2(code_at(f, at - 1));
    f->late += size2(code_at(f, at + 1));
    f->prompt += size2(p);
    f->at += BIT;
    if (++f->since == CLOCK_BITS) {
        /* The top of a curve through the three, a part of the way. */
        float bend = f->early + f->late - 2.0f * f->prompt;

        if (bend < 0.0f) {
            double off = 0.5 * (f->early - f->late) / bend;

            off += (double)at - (f->at - BIT);
            f->at += 0.5 * fmax(-1.0, fmin(1.0, off));
        }
        f->early = f->late = f->prompt = 0.0f;
        f->since = 0;
    }
    d = against(f, p);
    f->last = p;
    f->differs = d;
    return d;
}

static int descramble(struct frame *f, int bit) {
    int out = bit ^ (f->state >> 3 & 1) ^ (f->state >> 6 & 1);

    f->state = (f->state << 1 | bit) & 0x7f;
    return out;
}

/* A little of what a decision leaves over goes to the offset. */
static void follow(struct frame *f, struct point d, double decided) {
    double left = atan2(d.im, d.re) - decided;

    while (left > M_PI)
        left -= 2.0 * M_PI;
    while (left < -M_PI)
        left += 2.0 * M_PI;
    f->turn += 0.02 * left;
}

static void remember(struct frame *f, int turned) {
    if (f->bits >= PREAMBLE_BITS + HEADER_BITS + 1)
        return;
    f->points[f->bits] = f->last;
    f->phases[f->bits] =
        (unsigned char)((f->bits ? f->phases[f->bits - 1] + turned : 0) & 3);
    f->bits++;
}

static int one_bit(struct frame *f) {
    struct point d = next_code(f);
    int bit = d.re < 0;

    remember(f, bit ? 2 : 0);
    follow(f, d, bit ? M_PI : 0.0);
    return descramble(f, bit);
}

/* Which quarter turn a phase is nearest, 0 to 3. */
static int quarter(struct point d) {
    return (int)lrint(atan2(d.im, d.re) / (M_PI / 2)) & 3;
}

/* Two bits by the quarter turn, first bit lowest (table 15-3). */
static int two_bits(int turned) {
    static const int first_second[4] = { 0, 2, 3, 1 };

    return first_second[turned];
}

static int bit_pair(struct frame *f) {
    struct point d = next_code(f);
    int turned = quarter(d), pair = two_bits(turned), first;

    remember(f, turned);
    follow(f, d, turned * M_PI / 2);
    first = descramble(f, pair & 1);
    return first | descramble(f, pair >> 1) << 1;
}

/* The offset, from bits that are each one way up or the other: twice the turn
   between two does not care which. */
static int learn_turn(struct frame *f, struct wifi_phy_frame *out) {
    double re = 0.0, im = 0.0, energy = 0.0, coded = 0.0, share;
    size_t at = (size_t)f->at, n;
    struct point last = code_at(f, at);
    int k;

    for (k = 1; k <= 32; k++) {
        struct point p = code_at(f, at + (size_t)k * BIT);
        double a = p.re * last.re + p.im * last.im;
        double b = p.im * last.re - p.re * last.im;

        re += a * a - b * b;
        im += 2.0 * a * b;
        coded += size2(p);
        last = p;
    }
    for (n = at + BIT; n < at + 33 * BIT; n++)
        energy += f->i[n] * f->i[n] + f->q[n] * f->q[n];
    f->turn = atan2(im, re) / 2.0;
    out->power = (float)(energy / (32 * BIT));
    share = coded / (energy + 1e-20);
    /* A twentieth of the noise is in the code too. */
    share = fmin(0.9999, fmax(0.0501, share));
    out->snr_db = (float)(10.0 * log10((share - 0.05) / (1.0 - share)));
    out->offset_hz = f->turn * 1e6 / (2.0 * M_PI);
    return share > 0.5 * OPENING_SHARE;
}

/* CRC-16 over the header's first 32 bits, as sent (15.2.3.7). */
static unsigned header_check(const unsigned char *bits) {
    unsigned reg = 0xffff;
    int n;

    for (n = 0; n < 32; n++) {
        unsigned back = (reg >> 15 ^ bits[n]) & 1;

        reg = (reg << 1 & 0xffff) ^ (back ? 0x1021 : 0);
    }
    return ~reg & 0xffff;
}

static unsigned low_first(const unsigned char *bits, int count) {
    unsigned value = 0;
    int n;

    for (n = 0; n < count; n++)
        value |= (unsigned)bits[n] << n;
    return value;
}

/* Rate and length out of a header whose check passes. Returns 0 when it does
   not, or names a rate there is not. */
static int read_header(const unsigned char *bits, struct wifi_phy_frame *out,
                       unsigned *microseconds) {
    unsigned want = 0, rate = low_first(bits, 8), n;

    for (n = 0; n < 16; n++)
        want = want << 1 | bits[32 + n];
    if (header_check(bits) != want)
        return 0;
    *microseconds = low_first(bits + 16, 16);
    out->rate_kbps = (int)rate * 100;
    switch (rate) {
    case 10:
        out->length = (int)(*microseconds / 8);
        break;
    case 20:
        out->length = (int)(*microseconds / 4);
        break;
    case 55:
        out->length = (int)(*microseconds * 11 / 16);
        break;
    case 110:
        /* A microsecond is more than an octet, so one too many is said. */
        out->length = (int)(*microseconds * 11 / 8) - bits[15];
        break;
    default:
        return 0;
    }
    return out->length > 0 && out->length <= WIFI_PSDU_MAX;
}

static void trace_point(struct wifi_trace *t, struct point d, float scale) {
    if (t->points >= WIFI_TRACE_POINTS)
        return;
    t->point_i[t->points] = d.re * scale;
    t->point_q[t->points++] = d.im * scale;
}

/* ---- 5.5 and 11 Mb/s ---- */

/*
 * The eight chips of a symbol carry the data, so what the path did to them has
 * to be undone: a chip is less than two samples and an echo one sample late is
 * enough to turn one word into another. The preamble and the header are known
 * by now, and a filter is fitted that makes the code out of them. It takes two
 * samples a chip, so it settles where between samples the chips are as well.
 */
#define TAPS 16
#define TRAIN_BITS 120
#define CHIP_STEP 2          /* of the filter's samples */
#define BETWEEN 8            /* samples used for one between them */

struct chips {
    const float *i, *q;
    size_t end;              /* where the first symbol begins */
    double turn;             /* radians a sample */
    double c, s, step_c, step_s;     /* the turning at the next one taken */
    long next;               /* the next of the filter's samples, from `end` */
    float x[TAPS][2];        /* the newest last */
    double w[TAPS][2];
};

/* The filter's samples come 11 to 10 of ours, so 11 places between two are all
   there are. */
static void place(struct chips *x, long n, float *out) {
    long whole = n * 10 / CHIPS, part = n * 10 % CHIPS, at;
    const float *u;
    float re = 0.0f, im = 0.0f, c, s;
    double angle;
    int k;

    if (part < 0) {
        whole--;
        part += CHIPS;
    }
    u = table.between[part];
    at = (long)x->end + whole - BETWEEN / 2 + 1;
    for (k = 0; k < BETWEEN; k++) {
        re += u[k] * x->i[at + k];
        im += u[k] * x->q[at + k];
    }
    if (n % 1024 == 0 || n != x->next) {
        angle = -x->turn * (double)n * 10.0 / CHIPS;
        x->c = cos(angle);
        x->s = sin(angle);
    }
    c = (float)x->c;
    s = (float)x->s;
    out[0] = re * c - im * s;
    out[1] = re * s + im * c;
    angle = x->c * x->step_c - x->s * x->step_s;
    x->s = x->c * x->step_s + x->s * x->step_c;
    x->c = angle;
    x->next = n + 1;
}

/* Fill the window for the chip that begins at filter sample `first`. */
static void window_at(struct chips *x, long first) {
    int k;

    for (k = 0; k < TAPS; k++)
        place(x, first + 1 - TAPS / 2 + k, x->x[k]);
}

static void next_chip(struct chips *x, double *re, double *im) {
    int k;

    *re = *im = 0.0;
    for (k = 0; k < TAPS; k++) {
        *re += x->w[k][0] * x->x[k][0] + x->w[k][1] * x->x[k][1];
        *im += x->w[k][0] * x->x[k][1] - x->w[k][1] * x->x[k][0];
    }
}

static void move_on(struct chips *x) {
    int k;

    memmove(x->x[0], x->x[CHIP_STEP],
            (TAPS - CHIP_STEP) * sizeof(x->x[0]));
    for (k = TAPS - CHIP_STEP; k < TAPS; k++)
        place(x, x->next, x->x[k]);
}

/* Solve a w = b, where a is Hermitian and positive. */
static void solve(double a[TAPS][TAPS][2], double b[TAPS][2]) {
    int r, c, k;

    for (k = 0; k < TAPS; k++)
        for (r = k + 1; r < TAPS; r++) {
            double size = a[k][k][0];
            double re = a[r][k][0] / size, im = a[r][k][1] / size;

            for (c = k; c < TAPS; c++) {
                a[r][c][0] -= re * a[k][c][0] - im * a[k][c][1];
                a[r][c][1] -= re * a[k][c][1] + im * a[k][c][0];
            }
            b[r][0] -= re * b[k][0] - im * b[k][1];
            b[r][1] -= re * b[k][1] + im * b[k][0];
        }
    for (k = TAPS - 1; k >= 0; k--) {
        for (c = k + 1; c < TAPS; c++) {
            b[k][0] -= a[k][c][0] * b[c][0] - a[k][c][1] * b[c][1];
            b[k][1] -= a[k][c][0] * b[c][1] + a[k][c][1] * b[c][0];
        }
        b[k][0] /= a[k][k][0];
        b[k][1] /= a[k][k][0];
    }
}

static const double quarter_c[4] = { 1, 0, -1, 0 };
static const double quarter_s[4] = { 0, 1, 0, -1 };

/* The offset again, from every bit behind: each half of them against the
   other, with what was sent taken out. */
static double finer_turn(const struct frame *f, int bits) {
    double half[2][2] = { { 0 } };
    int k;

    for (k = 0; k < bits; k++) {
        const struct point p = f->points[f->bits - bits + k];
        int phase = f->phases[f->bits - bits + k];
        double angle = -f->turn * k;
        double a = p.re * quarter_c[phase] + p.im * quarter_s[phase];
        double b = p.im * quarter_c[phase] - p.re * quarter_s[phase];
        double *sum = half[k >= bits / 2];

        sum[0] += a * cos(angle) - b * sin(angle);
        sum[1] += a * sin(angle) + b * cos(angle);
    }
    return f->turn + atan2(half[1][1] * half[0][0] - half[1][0] * half[0][1],
                           half[1][0] * half[0][0] + half[1][1] * half[0][1]) /
                         (bits / 2);
}

/*
 * The noise, from how far each bit is from the one before it once what was sent
 * is taken out, and so the level over it. The code's share of the energy only
 * says it while the noise is louder than what the code has not got of a chip's
 * shape.
 */
static void learn_level(const struct frame *f, int bits,
                        struct wifi_phy_frame *out) {
    double c = cos(f->turn), s = sin(f->turn), apart = 0.0, noise;
    int k;

    for (k = f->bits - bits + 1; k < f->bits; k++) {
        const struct point p = f->points[k], l = f->points[k - 1];
        int turned = (f->phases[k] - f->phases[k - 1]) & 3;
        double uc = c * quarter_c[turned] - s * quarter_s[turned];
        double us = s * quarter_c[turned] + c * quarter_s[turned];
        double a = p.re - (l.re * uc - l.im * us);
        double b = p.im - (l.re * us + l.im * uc);

        apart += a * a + b * b;
    }
    noise = apart / (2.0 * (bits - 1)) + 1e-20;
    out->snr_db = (float)(10.0 * log10(fmax(out->power / noise - 1.0, 0.01)));
}

static void fit(struct chips *x, const struct frame *f, int bits) {
    static const signed char barker[CHIPS] = BARKER;
    double a[TAPS][TAPS][2] = { { { 0 } } };
    int k, c, r, t;

    memset(x->w, 0, sizeof(x->w));
    window_at(x, -(long)bits * CHIPS * CHIP_STEP);
    for (k = bits; k > 0; k--) {
        int phase = f->phases[f->bits - k];

        for (c = 0; c < CHIPS; c++) {
            double re = barker[c] * quarter_c[phase];
            double im = barker[c] * quarter_s[phase];

            for (r = 0; r < TAPS; r++) {
                const float *u = x->x[r];

                for (t = 0; t <= r; t++) {
                    a[r][t][0] += u[0] * x->x[t][0] + u[1] * x->x[t][1];
                    a[r][t][1] += u[1] * x->x[t][0] - u[0] * x->x[t][1];
                }
                x->w[r][0] += u[0] * re + u[1] * im;
                x->w[r][1] += u[1] * re - u[0] * im;
            }
            move_on(x);
        }
    }
    for (r = 0; r < TAPS; r++) {
        a[r][r][0] *= 1.001;
        for (t = 0; t < r; t++) {
            a[t][r][0] = a[r][t][0];
            a[t][r][1] = -a[r][t][1];
        }
    }
    solve(a, x->w);
}

/* How much of what a symbol leaves over goes back into the filter, which is
   how it keeps up with the sender's clock. */
#define KEEP_UP 0.02

static void read_cck(struct frame *f, struct wifi_phy_frame *out) {
    int fast = out->rate_kbps == 11000, bits = fast ? 8 : 4;
    int words = fast ? 64 : 4, symbols = (out->length * 8 + bits - 1) / bits;
    int known = f->bits < TRAIN_BITS ? f->bits : TRAIN_BITS;
    struct chips x = { .i = f->i, .q = f->q, .end = (size_t)lrint(f->at),
                       .next = -1 };
    int k, n, w, at = 0, phase = f->phases[f->bits - 1];

    x.turn = f->turn / BIT;
    x.step_c = cos(-x.turn * 10.0 / CHIPS);
    x.step_s = sin(-x.turn * 10.0 / CHIPS);
    fit(&x, f, known);
    for (k = 0; k < symbols; k++) {
        float re[8], im[8], seen[8][TAPS][2], best = -1.0f;
        struct point d = { 0, 0 }, turned;
        double energy = 1e-20;
        int word = 0, now, pair;

        for (n = 0; n < 8; n++) {
            double a, b;

            next_chip(&x, &a, &b);
            re[n] = (float)a;
            im[n] = (float)b;
            memcpy(seen[n], x.x, sizeof(x.x));
            move_on(&x);
        }
        for (w = 0; w < words; w++) {
            const float *u = table.cck_i[fast][w], *v = table.cck_q[fast][w];
            struct point p = { 0, 0 };
            float size;

            for (n = 0; n < 8; n++) {
                p.re += re[n] * u[n] + im[n] * v[n];
                p.im += im[n] * u[n] - re[n] * v[n];
            }
            /* The phase is known too, but for which quarter it is in. */
            size = fmaxf(fabsf(p.re), fabsf(p.im));
            if (size > best) {
                best = size;
                d = p;
                word = w;
            }
        }
        now = quarter(d);
        /* Every other symbol is half a turn on. */
        pair = two_bits((now - phase - (k & 1 ? 2 : 0)) & 3) | word << 2;
        turned.re = (float)(d.re * quarter_c[phase] + d.im * quarter_s[phase]);
        turned.im = (float)(d.im * quarter_c[phase] - d.re * quarter_s[phase]);
        phase = now;
        trace_point(&out->trace, turned, 0.125f);
        for (n = 0; n < bits && at < out->length * 8; n++, at++)
            out->octets[at / 8] |=
                (uint8_t)(descramble(f, pair >> n & 1) << at % 8);
        for (w = 0; w < TAPS; w++)
            energy += seen[4][w][0] * seen[4][w][0] +
                      seen[4][w][1] * seen[4][w][1];
        for (n = 0; n < 8; n++) {
            float u = table.cck_i[fast][word][n], v = table.cck_q[fast][word][n];
            double a = u * quarter_c[now] - v * quarter_s[now] - re[n];
            double b = u * quarter_s[now] + v * quarter_c[now] - im[n];

            a *= KEEP_UP / energy;
            b *= KEEP_UP / energy;
            for (w = 0; w < TAPS; w++) {
                x.w[w][0] += seen[n][w][0] * a + seen[n][w][1] * b;
                x.w[w][1] += seen[n][w][1] * a - seen[n][w][0] * b;
            }
        }
    }
}

static void read_barker(struct frame *f, struct wifi_phy_frame *out) {
    int two = out->rate_kbps == 2000, at, n;
    float scale = 1.0f / (size2(f->last) + 1e-20f);

    for (at = 0; at < out->length * 8; at += two ? 2 : 1) {
        int bits = two ? bit_pair(f) : one_bit(f);

        trace_point(&out->trace, f->differs, scale);
        for (n = 0; n < (two ? 2 : 1); n++)
            out->octets[at / 8] |= (uint8_t)((bits >> n & 1) << (at % 8 + n));
    }
}

enum wifi_phy_result wifi_dsss_read(const float *i, const float *q,
                                    size_t count, size_t from,
                                    struct wifi_phy_frame *out) {
    struct frame f = { .i = i, .q = q, .count = count };
    unsigned char header[HEADER_BITS];
    unsigned seen = 0, microseconds;
    int n, quick = -1;

    tables();
    if (from < BIT)
        from += BIT;         /* the filter reaches a little further back */
    /* The whole of a preamble, and the header after it. */
    out->need = from + (PREAMBLE_BITS + HEADER_BITS + 2) * BIT + 2;
    if (out->need > count)
        return WIFI_PHY_MORE;
    f.at = (double)from;
    out->format = WIFI_FORMAT_B;
    out->width_mhz = 20;
    out->rate_kbps = out->length = 0;
    out->trace.points = out->trace.carriers = 0;
    out->end = from + 32 * BIT;
    if (!learn_turn(&f, out))
        return WIFI_PHY_NOTHING;
    f.last = code_at(&f, from);
    remember(&f, 0);
    f.at += BIT;
    out->end = from + (PREAMBLE_BITS - 20) * BIT;
    for (n = 0; n < PREAMBLE_BITS && quick < 0; n++) {
        int bit = one_bit(&f);

        /* A run of ones leads to one end and a run of zeros to the other. */
        seen = (seen << 1 | (unsigned)bit) & 0xffffff;
        if ((seen & 0xffff) == LONG_END && (seen >> 16 & 0xff) == 0xff)
            quick = 0;
        else if ((seen & 0xffff) == SHORT_END && !(seen >> 16 & 0xff))
            quick = 1;
    }
    if (quick < 0)
        return WIFI_PHY_NOTHING;
    for (n = 0; n < HEADER_BITS; n++) {
        if (quick) {
            int pair = bit_pair(&f);

            header[n++] = (unsigned char)(pair & 1);
            header[n] = (unsigned char)(pair >> 1);
        } else {
            header[n] = (unsigned char)one_bit(&f);
        }
    }
    {
        size_t before = quick ? 96 * BIT : 192 * BIT, now = (size_t)f.at;

        out->start = now > before ? now - before : 0;
        out->end = now;
    }
    if (!read_header(header, out, &microseconds))
        return WIFI_PHY_BAD_SIGNAL;
    out->end += (size_t)microseconds * BIT;
    /* A slow clock over the longest frame, and what the filter reaches. */
    out->need = out->end + 3 * BIT;
    if (out->need > count)
        return WIFI_PHY_MORE;
    memset(out->octets, 0, (size_t)out->length);
    f.turn = finer_turn(&f, f.bits < TRAIN_BITS ? f.bits : TRAIN_BITS);
    out->offset_hz = f.turn * 1e6 / (2.0 * M_PI);
    learn_level(&f, f.bits < TRAIN_BITS ? f.bits : TRAIN_BITS, out);
    out->trace.bits_per_point = out->rate_kbps == 1000 ? 1 : 2;
    if (out->rate_kbps > 2000)
        read_cck(&f, out);
    else
        read_barker(&f, out);
    return WIFI_PHY_OCTETS;
}
