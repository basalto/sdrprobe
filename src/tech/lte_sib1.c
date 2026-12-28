#include "tech/lte_sib1.h"

#include <math.h>
#include <string.h>

#include "tech/lte_dsp.h"
#include "tech/lte_gold.h"
#include "tech/lte_transport.h"
#include "tech/lte_turbo.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MAX_FFT (LTE_FFT_SIZE * LTE_MAX_RATE_FACTOR)
#define SUBFRAME5_SLOT 10
#define TURBO_ITERATIONS 8

int lte_rate_factor(int prb) {
    switch (prb) {
    case 6: return 1;
    case 15: return 2;
    case 25: return 4;
    case 50: case 75: return 8;
    case 100: return 16;
    default: return 0;
    }
}

/* ------------------------------------------------------------------ */
/* Samples to a grid.                                                  */
/* ------------------------------------------------------------------ */

int lte_rate_multiple(double sample_rate) {
    int factor;

    for (factor = 1; factor <= LTE_MAX_RATE_FACTOR; factor *= 2)
        if (fabs(sample_rate - factor * LTE_SAMPLE_RATE_HZ) <= 1.0)
            return factor;
    return 0;
}

size_t lte_decimate(const float *i_samples, const float *q_samples,
                    size_t pair_count, int factor, float *i_out, float *q_out,
                    size_t max) {
    /* A windowed sinc cut at half the new rate. Only the middle 1.08 MHz is
       used, so what folds back from past the edge lands outside it. */
    float taps[8 * LTE_MAX_RATE_FACTOR + 1];
    int half = 4 * factor, t;
    size_t n, count = pair_count / (size_t)factor;
    double sum = 0.0;

    if (count > max)
        count = max;
    if (factor == 1) {
        memcpy(i_out, i_samples, count * sizeof(*i_out));
        memcpy(q_out, q_samples, count * sizeof(*q_out));
        return count;
    }
    for (t = -half; t <= half; t++) {
        double x = M_PI * t / factor;
        double tap = (t ? sin(x) / x : 1.0) *
                     (0.54 + 0.46 * cos(M_PI * t / (half + 1)));
        taps[t + half] = (float)tap;
        sum += tap;
    }
    for (t = 0; t <= 2 * half; t++)
        taps[t] = (float)(taps[t] / sum);
    for (n = 0; n < count; n++) {
        long centre = (long)n * factor;
        float si = 0.0f, sq = 0.0f;
        for (t = -half; t <= half; t++) {
            long at = centre + t;
            if (at < 0 || (size_t)at >= pair_count)
                continue;
            si += taps[t + half] * i_samples[at];
            sq += taps[t + half] * q_samples[at];
        }
        i_out[n] = si;
        q_out[n] = sq;
    }
    return count;
}

static void fft(float *re, float *im, int size) {
    int i, j = 0, length, k;

    for (i = 1; i < size; i++) {
        int bit = size >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (length = 2; length <= size; length *= 2) {
        double step = -2.0 * M_PI / length;
        for (k = 0; k < length / 2; k++) {
            float wr = (float)cos(step * k), wi = (float)sin(step * k);
            for (i = k; i < size; i += length) {
                int o = i + length / 2;
                float tr = re[o] * wr - im[o] * wi;
                float ti = re[o] * wi + im[o] * wr;
                re[o] = re[i] - tr;
                im[o] = im[i] - ti;
                re[i] += tr;
                im[i] += ti;
            }
        }
    }
}

/* Where a symbol's useful part begins, in a subframe `factor` times as dense
   as the narrow grid. */
static size_t useful_offset(int symbol, int factor) {
    int in_slot = symbol % 7;

    return (size_t)factor *
           (size_t)(symbol / 7 * LTE_SLOT_SAMPLES + LTE_CP_FIRST_SAMPLES +
                    in_slot * (LTE_FFT_SIZE + LTE_CP_REST_SAMPLES));
}

static void read_grid(const float *si, const float *sq, int factor,
                      double offset_hz, double sample_rate, int prb,
                      struct lte_sib1_work *w) {
    float re[MAX_FFT], im[MAX_FFT];
    int size = LTE_FFT_SIZE * factor, half = prb * LTE_SC_PER_PRB / 2;
    /* Take the transform a little early: inside the prefix the shift is a
       phase slope and past the end it is the next symbol. */
    int early = LTE_CP_REST_SAMPLES * factor / 4;
    double step = -2.0 * M_PI * offset_hz / sample_rate;
    int symbol, n, k;

    for (symbol = 0; symbol < LTE_SUBFRAME_SYMBOLS; symbol++) {
        size_t start = useful_offset(symbol, factor) - (size_t)early;
        for (n = 0; n < size; n++) {
            size_t at = start + (size_t)n;
            double phase = step * (double)at;
            float cr = (float)cos(phase), ci = (float)sin(phase);
            re[n] = si[at] * cr - sq[at] * ci;
            im[n] = si[at] * ci + sq[at] * cr;
        }
        fft(re, im, size);
        for (k = 0; k < 2 * half; k++) {
            int subcarrier = k < half ? k - half : k - half + 1;
            int bin = subcarrier < 0 ? subcarrier + size : subcarrier;
            double phase = 2.0 * M_PI * subcarrier * early / size;
            float cr = (float)cos(phase), ci = (float)sin(phase);
            w->grid_re[symbol][k] = re[bin] * cr - im[bin] * ci;
            w->grid_im[symbol][k] = re[bin] * ci + im[bin] * cr;
        }
    }
}

/* ------------------------------------------------------------------ */
/* The channel, and the elements after it.                             */
/* ------------------------------------------------------------------ */

int lte_crs_wide(int pci, int prb, int slot, int symbol, int port, int *first,
                 float *real, float *imag) {
    /* The sequence is laid out for the widest cell and centred, so a narrower
       one starts part of the way in. */
    uint8_t c[2 * (LTE_MAX_PRB + 110)];
    int positions[LTE_PBCH_SUBCARRIERS / 6], m;

    if (!lte_crs_subcarriers(pci, slot, symbol, port, positions))
        return 0;
    lte_gold_sequence((uint32_t)(1024 * (7 * (slot + 1) + symbol + 1) *
                                     (2 * pci + 1) + 2 * pci + 1),
                      2 * (prb + 110), c);
    for (m = 0; m < 2 * prb; m++) {
        int at = 2 * (m + 110 - prb);
        real[m] = (float)((1 - 2 * (int)c[at]) / sqrt(2.0));
        imag[m] = (float)((1 - 2 * (int)c[at + 1]) / sqrt(2.0));
    }
    *first = positions[0];
    return 2 * prb;
}

/*
 * References to a channel: a Gaussian across frequency, taken about the mean
 * delay so that the slope a delay gives is not smoothed away. SMOOTHING is its
 * deviation in references, 45 kHz apart. Wider averages more noise, and no
 * recording here is dispersive enough to show what it costs: that end is
 * arithmetic. Two equal paths 3 us apart keep 0.70 of their size at 2.0 and
 * 0.24 at 4.0. The table is in .scratch/lte-sib1/issues/08.
 */
#define SMOOTHING 2.0
#define SMOOTHING_REACH 6

static void smooth_channel(float *re, float *im, int first, int width) {
    float r[LTE_MAX_SUBCARRIERS / 3], i[LTE_MAX_SUBCARRIERS / 3];
    float kernel[3][2 * SMOOTHING_REACH + 1];
    double sum_re = 0.0, sum_im = 0.0, slope;
    int count = 0, k, n, m;

    for (k = first; k < width; k += 3, count++) {
        r[count] = re[k];
        i[count] = im[k];
        if (count) {
            sum_re += r[count] * r[count - 1] + i[count] * i[count - 1];
            sum_im += i[count] * r[count - 1] - r[count] * i[count - 1];
        }
    }
    slope = atan2(sum_im, sum_re);
    for (n = 0; n < count; n++) {
        float cr = (float)cos(slope * n), ci = (float)-sin(slope * n);
        float t = r[n] * cr - i[n] * ci;
        i[n] = r[n] * ci + i[n] * cr;
        r[n] = t;
    }
    for (k = 0; k < 3; k++)
        for (m = -SMOOTHING_REACH; m <= SMOOTHING_REACH; m++) {
            double away = (m - k / 3.0) / SMOOTHING;
            kernel[k][m + SMOOTHING_REACH] = (float)exp(-0.5 * away * away);
        }
    for (k = 0; k < width; k++) {
        /* The reference at or below, and how many thirds past it. */
        int from = k - first + 3, past = from % 3, at = from / 3 - 1;
        double turn = slope * (k - first) / 3.0;
        float cr = (float)cos(turn), ci = (float)sin(turn);
        float weight = 0.0f, sr = 0.0f, si = 0.0f;

        for (m = -SMOOTHING_REACH; m <= SMOOTHING_REACH; m++) {
            float w = kernel[past][m + SMOOTHING_REACH];
            if (at + m < 0 || at + m >= count)
                continue;
            weight += w;
            sr += w * r[at + m];
            si += w * i[at + m];
        }
        sr /= weight;
        si /= weight;
        re[k] = sr * cr - si * ci;
        im[k] = sr * ci + si * cr;
    }
}

/*
 * One port's channel, one value a subcarrier for the whole subframe. A port's
 * references move by three subcarriers between the symbols that carry them,
 * so taking all of them leaves one every three.
 */
static void estimate_channel(const struct lte_control_config *cfg, int port,
                             struct lte_sib1_work *w) {
    static const int symbols[2][2] = { {0, 4}, {1, -1} };
    float *re = w->channel_re[port], *im = w->channel_im[port];
    int seen[LTE_MAX_SUBCARRIERS] = {0};
    int width = cfg->prb * LTE_SC_PER_PRB, lowest = width, slot, s, m, k;

    memset(re, 0, sizeof(w->channel_re[0]));
    memset(im, 0, sizeof(w->channel_im[0]));
    for (slot = 0; slot < 2; slot++)
        for (s = 0; s < 2; s++) {
            float pr[2 * LTE_MAX_PRB], pi[2 * LTE_MAX_PRB];
            int l = symbols[port >= 2][s], first, count;
            if (l < 0)
                continue;
            count = lte_crs_wide(cfg->pci, cfg->prb, SUBFRAME5_SLOT + slot, l,
                                 port, &first, pr, pi);
            if (count && first < lowest)
                lowest = first;
            for (m = 0; m < count; m++) {
                float gr, gi;
                k = first + 6 * m;
                gr = w->grid_re[7 * slot + l][k];
                gi = w->grid_im[7 * slot + l][k];
                re[k] += gr * pr[m] + gi * pi[m];
                im[k] += gi * pr[m] - gr * pi[m];
                seen[k]++;
            }
        }
    for (k = lowest; k < width; k += 3)
        if (seen[k]) {
            re[k] /= (float)seen[k];
            im[k] /= (float)seen[k];
        }
    smooth_channel(re, im, lowest, width);
}

/*
 * What is left of the frequency error, from how far each reference turned
 * between the subframe's two slots. It reaches 1 kHz either way.
 *
 * It is this cell's references and not the cyclic prefix, which is every
 * signal's in the band: beside a stronger neighbour the prefix read 3.3 kHz
 * out, time after time, on a 20 MHz cell whose own references were right.
 */
static double reference_offset(const struct lte_control_config *cfg,
                               const struct lte_sib1_work *w) {
    double re = 0.0, im = 0.0;
    int port, l, m;

    for (port = 0; port < cfg->ports && port < 2; port++)
        for (l = 0; l < 5; l += 4) {
            float pr[2][2 * LTE_MAX_PRB], pi[2][2 * LTE_MAX_PRB];
            int first, count, slot;

            for (slot = count = 0; slot < 2; slot++)
                count = lte_crs_wide(cfg->pci, cfg->prb, SUBFRAME5_SLOT + slot,
                                     l, port, &first, pr[slot], pi[slot]);
            for (m = 0; m < count; m++) {
                double h[2][2];
                for (slot = 0; slot < 2; slot++) {
                    float gr = w->grid_re[7 * slot + l][first + 6 * m];
                    float gi = w->grid_im[7 * slot + l][first + 6 * m];
                    h[slot][0] = gr * pr[slot][m] + gi * pi[slot][m];
                    h[slot][1] = gi * pr[slot][m] - gr * pi[slot][m];
                }
                re += h[1][0] * h[0][0] + h[1][1] * h[0][1];
                im += h[1][1] * h[0][0] - h[1][0] * h[0][1];
            }
        }
    return atan2(im, re) / (2.0 * M_PI) * LTE_SAMPLE_RATE_HZ / LTE_SLOT_SAMPLES;
}

/* How well port 0's references of one slot number fit a symbol: near 1 when
   the subframe is the one supposed, and small when it is not. */
static float reference_fit(const struct lte_control_config *cfg, int slot,
                           const struct lte_sib1_work *w) {
    float pr[2 * LTE_MAX_PRB], pi[2 * LTE_MAX_PRB];
    int first, m, count;
    float before_re = 0.0f, before_im = 0.0f, re = 0.0f, im = 0.0f, all = 0.0f;

    count = lte_crs_wide(cfg->pci, cfg->prb, slot, 0, 0, &first, pr, pi);
    for (m = 0; m < count; m++) {
        int k = first + 6 * m;
        float gr = w->grid_re[0][k], gi = w->grid_im[0][k];
        float hr = gr * pr[m] + gi * pi[m], hi = gi * pr[m] - gr * pi[m];
        if (m) {
            float dr = hr * before_re + hi * before_im;
            float di = hi * before_re - hr * before_im;
            re += dr;
            im += di;
            all += hypotf(dr, di);
        }
        before_re = hr;
        before_im = hi;
    }
    return all > 0.0f ? hypotf(re, im) / all : 0.0f;
}

/*
 * Elements to soft bits, positive for zero. With two ports or four they come
 * in pairs under a space-frequency code; with four, successive pairs take
 * ports 0 and 2, then 1 and 3. Every caller hands over whole pairs, adjacent
 * but for a reference signal.
 */
static void element_bits(const struct lte_control_config *cfg,
                         const struct lte_sib1_work *w, int symbol,
                         const int *subcarriers, int count, int *pair,
                         float *out) {
    const float *re = w->grid_re[symbol], *im = w->grid_im[symbol];
    int n;

    if (cfg->ports == 1) {
        for (n = 0; n < count; n++) {
            int k = subcarriers[n];
            float hr = w->channel_re[0][k], hi = w->channel_im[0][k];
            *out++ = hr * re[k] + hi * im[k];
            *out++ = hr * im[k] - hi * re[k];
        }
        return;
    }
    for (n = 0; n + 1 < count; n += 2, (*pair)++) {
        int a = subcarriers[n], b = subcarriers[n + 1];
        int p = cfg->ports == 4 ? *pair & 1 : 0;
        int q = cfg->ports == 4 ? p + 2 : 1;
        float h0r = 0.5f * (w->channel_re[p][a] + w->channel_re[p][b]);
        float h0i = 0.5f * (w->channel_im[p][a] + w->channel_im[p][b]);
        float h1r = 0.5f * (w->channel_re[q][a] + w->channel_re[q][b]);
        float h1i = 0.5f * (w->channel_im[q][a] + w->channel_im[q][b]);
        /* conj(h0) * ra + h1 * conj(rb), then conj(h0) * rb - h1 * conj(ra) */
        *out++ = h0r * re[a] + h0i * im[a] + h1r * re[b] + h1i * im[b];
        *out++ = h0r * im[a] - h0i * re[a] + h1i * re[b] - h1r * im[b];
        *out++ = h0r * re[b] + h0i * im[b] - h1r * re[a] - h1i * im[a];
        *out++ = h0r * im[b] - h0i * re[b] - h1i * re[a] + h1r * im[a];
    }
}

static void descramble(uint32_t seed, float *soft, int count, uint8_t *c) {
    int n;

    lte_gold_sequence(seed, count, c);
    for (n = 0; n < count; n++)
        if (c[n])
            soft[n] = -soft[n];
}

/* ------------------------------------------------------------------ */
/* The three channels of the subframe, one after another.              */
/* ------------------------------------------------------------------ */

static int read_cfi(const struct lte_control_config *cfg,
                    struct lte_sib1_work *w, float *score) {
    float soft[LTE_CFI_BITS], total = 0.0f, best = 0.0f;
    int first[4], i, n, pair = 0, cfi = 0;

    lte_cfi_groups(cfg, first);
    for (i = 0; i < 4; i++) {
        struct lte_reg reg;
        lte_reg_at(cfg, 0, first[i], &reg);
        element_bits(cfg, w, 0, reg.subcarrier, 4, &pair, soft + 8 * i);
    }
    descramble((uint32_t)((SUBFRAME5_SLOT / 2 + 1) * (2 * cfg->pci + 1) * 512 +
                          cfg->pci),
               soft, LTE_CFI_BITS, w->sequence);
    for (n = 0; n < LTE_CFI_BITS; n++)
        total += fabsf(soft[n]);
    for (i = 1; i <= 3; i++) {
        uint8_t word[LTE_CFI_BITS];
        float sum = 0.0f;
        lte_cfi_codeword(i, word);
        for (n = 0; n < LTE_CFI_BITS; n++)
            sum += word[n] ? -soft[n] : soft[n];
        if (!cfi || sum > best) {
            best = sum;
            cfi = i;
        }
    }
    *score = total > 0.0f ? best / total : 0.0f;
    return cfi;
}

/* Three coded streams to a transport block, against its own 24 bits of
   parity. */
static int decode_transport(const struct lte_rm_plan *plan, const float *d0,
                            const float *d1, const float *d2,
                            int transport_bits, uint8_t *bits) {
    uint8_t block[LTE_TURBO_MAX_K];
    const uint8_t *start = block + plan->fillers;
    unsigned int parity = 0;
    int n, any = 0;

    lte_turbo_decode(d0, d1, d2, plan->k, TURBO_ITERATIONS, block);
    for (n = 0; n < transport_bits; n++)
        any |= start[n];
    for (n = 0; n < 24; n++)
        parity = (parity << 1) | start[transport_bits + n];
    /* All zeros is a codeword of everything and passes every parity. */
    if (!any || lte_crc24a(start, transport_bits) != parity)
        return 0;
    memcpy(bits, start, (size_t)transport_bits);
    return 1;
}

static int transport_plan(const struct lte_assignment *a,
                          struct lte_rm_plan *plan) {
    int whole = a->transport_bits + 24, k = lte_turbo_fit(whole);

    return k && lte_rm_plan_make(plan, k, k - whole) == 0;
}

/* The order the versions are sent in, one every other frame. */
static const int version_order[4] = { 0, 2, 3, 1 };

/* An assignment's descrambled soft bits into w->soft. Returns how many. */
static int assigned_bits(const struct lte_control_config *cfg, int cfi,
                         const struct lte_assignment *a,
                         struct lte_sib1_work *w) {
    int symbol, count = 0, pair = 0;

    for (symbol = 0; symbol < LTE_SUBFRAME_SYMBOLS; symbol++) {
        int here = lte_data_subcarriers(cfg, cfi, a, symbol, w->subcarriers);
        element_bits(cfg, w, symbol, w->subcarriers, here, &pair,
                     w->soft + count);
        count += 2 * here;
    }
    descramble((uint32_t)(LTE_SI_RNTI * 16384u +
                          SUBFRAME5_SLOT / 2 * 512u + (unsigned)cfg->pci),
               w->soft, count, w->sequence);
    return count;
}

static int read_assignment(const struct lte_control_config *cfg,
                           const struct lte_assignment *a,
                           struct lte_sib1_work *w,
                           struct lte_sib1_block *out) {
    float d[3][LTE_TURBO_MAX_K + LTE_TURBO_TAIL];
    struct lte_rm_plan plan;
    int count = assigned_bits(cfg, out->cfi, a, w), n, v;
    double mean = 0.0;

    /* The fillers go in as a certainty of fixed size, so the rest has to be of
       a known one. */
    for (n = 0; n < count; n++)
        mean += fabsf(w->soft[n]);
    if (!(mean > 0.0) || !transport_plan(a, &plan))
        return 0;
    mean /= count;
    for (n = 0; n < count; n++)
        w->soft[n] = (float)(w->soft[n] / mean);

    /* Format 1C leaves its version to the frame number, which is not known
       here. */
    for (v = 0; v < 4; v++) {
        int redundancy = a->redundancy >= 0 ? a->redundancy : version_order[v];
        lte_rate_dematch(&plan, redundancy, w->soft, count, d[0], d[1], d[2]);
        if (decode_transport(&plan, d[0], d[1], d[2], a->transport_bits,
                             out->bits)) {
            out->redundancy = redundancy;
            out->bit_count = a->transport_bits;
            out->copies = 1;
            return 1;
        }
        if (a->redundancy >= 0)
            break;
    }
    return 0;
}

/* The same block as before, whichever version it comes in. */
static int same_assignment(const struct lte_assignment *a,
                           const struct lte_assignment *b) {
    return a->format == b->format && a->distributed == b->distributed &&
           a->transport_bits == b->transport_bits && a->count == b->count &&
           !memcmp(a->prb[0], b->prb[0], (size_t)a->count * sizeof(int)) &&
           !memcmp(a->prb[1], b->prb[1], (size_t)a->count * sizeof(int));
}

/*
 * Sixteen bits of parity over this many tries let a wrong message through now
 * and then. Each reading that agrees is a vote for the one held and each that
 * does not is a vote against, so a wrong one that came first is replaced at
 * once and a right one that has been seen again is not given up for it.
 */
static void keep_assignment(struct lte_sib1_combine *c,
                            const struct lte_assignment *a) {
    if (c->votes && c->half == (c->frame & 1u) &&
        same_assignment(&c->assignment, a)) {
        c->votes++;
        return;
    }
    if (c->votes && --c->votes)
        return;
    c->votes = 1;
    c->half = c->frame & 1u;
    c->assignment = *a;
    c->copies = 0;
    memset(c->coded, 0, sizeof(c->coded));
}

/*
 * One more copy onto the pile, and whether that is enough. The version it is
 * in depends on where in the order the first one was, so there are four piles
 * and one of them is right.
 */
static int add_copy(const struct lte_control_config *cfg,
                    struct lte_sib1_combine *c, struct lte_sib1_work *w,
                    struct lte_sib1_block *out) {
    const struct lte_assignment *a = &c->assignment;
    float d[3][LTE_SIB1_CODED_MAX];
    struct lte_rm_plan plan;
    int count, begun, stream, n;

    if (!transport_plan(a, &plan) || plan.coded > LTE_SIB1_CODED_MAX)
        return 0;
    count = assigned_bits(cfg, out->cfi, a, w);
    c->copies++;
    for (begun = 0; begun < 4; begun++) {
        int version = version_order[(begun + c->frame / 2) & 3u];
        double mean = 0.0;
        int known = 0;

        lte_rate_dematch(&plan, version, w->soft, count, d[0], d[1], d[2]);
        for (n = 0; n < plan.fillers; n++)
            d[0][n] = 0.0f;
        for (stream = 0; stream < 3; stream++)
            for (n = 0; n < plan.coded; n++) {
                float sum = c->coded[begun][stream][n] += d[stream][n];
                d[stream][n] = sum;
                mean += fabsf(sum);
                known += sum != 0.0f;
            }
        if (!known)
            return 0;
        mean /= known;
        for (stream = 0; stream < 3; stream++)
            for (n = 0; n < plan.coded; n++)
                d[stream][n] = (float)(d[stream][n] / mean);
        for (n = 0; n < plan.fillers; n++)
            d[0][n] = LTE_RM_KNOWN_LLR;
        if (decode_transport(&plan, d[0], d[1], d[2], a->transport_bits,
                             out->bits)) {
            out->redundancy = version;
            out->bit_count = a->transport_bits;
            out->copies = c->copies;
            return 1;
        }
    }
    return 0;
}

static void say_assignment(struct lte_sib1_block *out,
                           const struct lte_assignment *a, int level) {
    out->status = LTE_SIB1_BAD_PARITY;
    out->format = a->format;
    out->level = level;
    out->distributed = a->distributed;
    out->blocks = a->count;
}

/*
 * Whether a subframe is where the ones before it say one should be. Every
 * tenth millisecond has one, so a time that is not a whole number of frames
 * later is a false detection, or a block with samples missing from the middle,
 * and adding it would add noise. The first may itself be the false one: with
 * nothing to back it, or after four in a row disagree, the grid starts again.
 */
static int on_grid(struct lte_sib1_combine *c, double seconds) {
    double steps = (seconds - c->last_seconds) / 0.010;
    double whole = floor(steps + 0.5);

    if (c->hits && (whole < 1.0 ||
                    fabs(steps - whole) * 0.010 > LTE_SIB1_GRID_SECONDS)) {
        c->misses++;
        if (c->hits > 1 && c->misses < 4)
            return 0;
        memset(c, 0, sizeof(*c));
    }
    if (c->hits)
        c->frame += (unsigned int)whole;
    c->hits++;
    c->misses = 0;
    c->last_seconds = seconds;
    return 1;
}

int lte_sib1_from_grid(const struct lte_control_config *cfg,
                       struct lte_sib1_work *w, struct lte_sib1_block *out) {
    return lte_sib1_from_grid_combined(cfg, 0.0, w, NULL, out);
}

int lte_sib1_from_grid_combined(const struct lte_control_config *cfg,
                                double seconds, struct lte_sib1_work *w,
                                struct lte_sib1_combine *combine,
                                struct lte_sib1_block *out) {
    int first[LTE_COMMON_CANDIDATES], level[LTE_COMMON_CANDIDATES];
    float soft[8 * LTE_BITS_PER_CCE];
    int port, regs, candidates, c, f, n;

    if (combine && !on_grid(combine, seconds))
        combine = NULL;
    out->status = LTE_SIB1_NO_MESSAGE;
    for (port = 0; port < cfg->ports; port++)
        estimate_channel(cfg, port, w);
    out->cfi = read_cfi(cfg, w, &out->cfi_score);
    regs = lte_control_layout(cfg, out->cfi, w->regs);
    if (!regs)
        return 0;
    lte_gold_sequence((uint32_t)(SUBFRAME5_SLOT / 2 * 512 + cfg->pci),
                      8 * regs, w->sequence);
    candidates = lte_common_candidates(regs / LTE_REGS_PER_CCE, first, level);
    for (c = 0; c < candidates; c++) {
        int from = first[c] * LTE_REGS_PER_CCE;
        int count = level[c] * LTE_REGS_PER_CCE;

        for (n = 0; n < count; n++) {
            const struct lte_reg *reg = &w->regs[from + n];
            int pair = 0;
            element_bits(cfg, w, reg->symbol, reg->subcarrier, 4, &pair,
                         soft + 8 * n);
        }
        for (n = 0; n < 8 * count; n++)
            if (w->sequence[8 * from + n])
                soft[n] = -soft[n];
        for (f = LTE_DCI_1A; f <= LTE_DCI_1C; f++) {
            uint8_t bits[LTE_DCI_MAX_BITS];
            struct lte_assignment a;

            if (!lte_dci_decode(soft, 8 * count,
                                lte_dci_bits((enum lte_dci_format)f, cfg->prb),
                                LTE_SI_RNTI, bits) ||
                !lte_assignment_parse((enum lte_dci_format)f, bits, cfg->prb,
                                      &a))
                continue;
            say_assignment(out, &a, level[c]);
            if (read_assignment(cfg, &a, w, out)) {
                out->status = LTE_SIB1_READ;
                return 1;
            }
            if (combine)
                keep_assignment(combine, &a);
            /* That overwrote the scrambling sequence. */
            lte_gold_sequence((uint32_t)(SUBFRAME5_SLOT / 2 * 512 + cfg->pci),
                              8 * regs, w->sequence);
        }
    }
    /* The control message is lost more often than the block it points at. It is
       the same every time, so once seen it is taken as read. */
    if (combine && combine->votes &&
        combine->half == (combine->frame & 1u)) {
        if (out->status == LTE_SIB1_NO_MESSAGE)
            say_assignment(out, &combine->assignment, 0);
        if (add_copy(cfg, combine, w, out)) {
            out->status = LTE_SIB1_READ;
            return 1;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Finding the subframe.                                               */
/* ------------------------------------------------------------------ */

/*
 * Where this cell's primary sequence sits in the first half-frame of the
 * samples, as the start of its useful part, or -1. Correlated in two halves
 * and with the frequency offset already in the reference, so what is left of
 * the offset does not matter. The best place is always returned: whether it is
 * any good is for the parity to say.
 */
static long find_primary(const float *si, const float *sq, size_t count,
                         int pci, double offset_hz) {
    float dr[LTE_SYNC_SUBCARRIERS], di[LTE_SYNC_SUBCARRIERS];
    float rr[LTE_FFT_SIZE], ri[LTE_FFT_SIZE];
    size_t at, places;
    float best = -1.0f;
    double energy = 0.0;
    long found = -1;
    int n, m;

    lte_pss_sequence(pci % 3, dr, di);
    for (n = 0; n < LTE_FFT_SIZE; n++) {
        double re = 0.0, im = 0.0;
        for (m = 0; m < LTE_SYNC_SUBCARRIERS; m++) {
            int subcarrier = m < 31 ? m - 31 : m - 30;
            double phase = 2.0 * M_PI * n *
                           (subcarrier + offset_hz / LTE_SUBCARRIER_SPACING_HZ) /
                           LTE_FFT_SIZE;
            re += dr[m] * cos(phase) - di[m] * sin(phase);
            im += dr[m] * sin(phase) + di[m] * cos(phase);
        }
        rr[n] = (float)re;
        ri[n] = (float)im;
    }
    if (count < LTE_FFT_SIZE)
        return -1;
    places = count - LTE_FFT_SIZE + 1;
    if (places > LTE_HALF_FRAME_SAMPLES)
        places = LTE_HALF_FRAME_SAMPLES;
    for (n = 0; n < LTE_FFT_SIZE; n++)
        energy += (double)si[n] * si[n] + (double)sq[n] * sq[n];
    for (at = 0; at < places; at++) {
        float score = 0.0f;
        int half;
        for (half = 0; half < 2; half++) {
            float re = 0.0f, im = 0.0f;
            for (n = half * LTE_FFT_SIZE / 2;
                 n < (half + 1) * LTE_FFT_SIZE / 2; n++) {
                float xi = si[at + (size_t)n], xq = sq[at + (size_t)n];
                re += xi * rr[n] + xq * ri[n];
                im += xq * rr[n] - xi * ri[n];
            }
            score += hypotf(re, im);
        }
        score = energy > 0.0 ? score * score / (float)energy : 0.0f;
        if (score > best) {
            best = score;
            found = (long)at;
        }
        if (at + 1 < places) {
            size_t in = at + LTE_FFT_SIZE;
            energy += (double)si[in] * si[in] + (double)sq[in] * sq[in] -
                      (double)si[at] * si[at] - (double)sq[at] * sq[at];
        }
    }
    return found;
}

int lte_sib1_find(const float *i_samples, const float *q_samples,
                  size_t pair_count, double sample_rate,
                  const struct lte_control_config *cfg,
                  double frequency_offset_hz, struct lte_sib1_work *w,
                  struct lte_sib1_block *out) {
    return lte_sib1_find_combined(i_samples, q_samples, pair_count,
                                  sample_rate, cfg, frequency_offset_hz, 0.0,
                                  w, NULL, out);
}

int lte_sib1_find_combined(const float *i_samples, const float *q_samples,
                           size_t pair_count, double sample_rate,
                           const struct lte_control_config *cfg,
                           double frequency_offset_hz, double seconds,
                           struct lte_sib1_work *w,
                           struct lte_sib1_combine *combine,
                           struct lte_sib1_block *out) {
    int factor;
    size_t narrow, length;
    long primary, start;

    if (!i_samples || !q_samples || !w || !out ||
        !lte_control_config_valid(cfg))
        return -1;
    memset(out, 0, sizeof(*out));
    factor = lte_rate_multiple(sample_rate);
    if (factor < lte_rate_factor(cfg->prb))
        return -1;
    length = (size_t)LTE_SUBFRAME_SAMPLES * (size_t)factor;
    narrow = lte_decimate(i_samples, q_samples, pair_count, factor,
                          w->narrow_i, w->narrow_q, LTE_SIB1_NARROW_MAX);
    primary = find_primary(w->narrow_i, w->narrow_q, narrow, cfg->pci,
                           frequency_offset_hz);
    if (primary < 0)
        return 0;

    /* Subframes 0 and 5 look alike to the primary sequence, and their
       reference signals do not. A failure in one subframe 5 leaves whatever
       the best of them reached in `out`. */
    for (start = (primary - LTE_PSS_USEFUL_OFFSET) * factor;
         start < 0 || (size_t)start + length <= pair_count;
         start += LTE_HALF_FRAME_SAMPLES * factor) {
        struct lte_sib1_block was = *out;
        const float *si, *sq;
        double offset;

        if (start < 0)
            continue;
        si = i_samples + start;
        sq = q_samples + start;
        read_grid(si, sq, factor, frequency_offset_hz, sample_rate, cfg->prb,
                  w);
        if (reference_fit(cfg, SUBFRAME5_SLOT, w) <= reference_fit(cfg, 0, w))
            continue;
        offset = frequency_offset_hz + reference_offset(cfg, w);
        read_grid(si, sq, factor, offset, sample_rate, cfg->prb, w);
        out->subframes++;
        out->subframe_start = (size_t)start;
        out->frequency_offset_hz = offset;
        if (lte_sib1_from_grid_combined(cfg, seconds + start / sample_rate, w,
                                        combine, out))
            return 1;
        if (was.status > out->status) {
            was.subframes = out->subframes;
            *out = was;
        }
    }
    return 0;
}
