#include "tech/lte_sib1.h"

#include <math.h>
#include <string.h>

#include "tech/lte_block_code.h"
#include "tech/lte_dsp.h"
#include "tech/lte_gold.h"
#include "tech/lte_transport.h"
#include "tech/lte_turbo.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define MAX_FFT (LTE_FFT_SIZE * LTE_MAX_RATE_FACTOR)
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
        lte_fft(re, im, size, 0);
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
            count = lte_crs_wide(cfg->pci, cfg->prb, 2 * w->subframe + slot,
                                 l, port, &first, pr, pi);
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
 * between the subframe's two slots. It reaches 1 kHz either way; past that it
 * comes back 2 kHz out, which slot_wrap() finds.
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
                count = lte_crs_wide(cfg->pci, cfg->prb,
                                     2 * w->subframe + slot, l, port, &first,
                                     pr[slot], pi[slot]);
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

/*
 * What reference_offset() left behind by wrapping: 0, or a whole turn a slot,
 * 2 kHz, either way. `w` holds the subframe with that offset removed.
 *
 * Symbols 0 and 4 are close enough to tell. Between them a right offset turns
 * nothing and one 2 kHz out turns 205 degrees. Their references are three
 * subcarriers apart, so each is held against the two that bracket it.
 */
static double slot_wrap(const struct lte_control_config *cfg,
                        const struct lte_sib1_work *w) {
    const double turn_hz = LTE_SAMPLE_RATE_HZ / LTE_SLOT_SAMPLES;
    /* Half of the 155 degrees that 205 is the other way round. */
    const double half = 77.0 * M_PI / 180.0;
    double re = 0.0, im = 0.0, turned;
    int port, slot, l, m;

    for (port = 0; port < cfg->ports && port < 2; port++)
        for (slot = 0; slot < 2; slot++) {
            float hr[2][2 * LTE_MAX_PRB], hi[2][2 * LTE_MAX_PRB];
            int first[2], count = 0, before;

            for (l = 0; l < 2; l++) {
                float pr[2 * LTE_MAX_PRB], pi[2 * LTE_MAX_PRB];

                count = lte_crs_wide(cfg->pci, cfg->prb,
                                     2 * w->subframe + slot, 4 * l, port,
                                     &first[l], pr, pi);
                for (m = 0; m < count; m++) {
                    float gr = w->grid_re[7 * slot + 4 * l][first[l] + 6 * m];
                    float gi = w->grid_im[7 * slot + 4 * l][first[l] + 6 * m];

                    hr[l][m] = gr * pr[m] + gi * pi[m];
                    hi[l][m] = gi * pr[m] - gr * pi[m];
                }
            }
            before = first[1] > first[0] ? 0 : -1;
            for (m = -before; m + before + 1 < count; m++) {
                double ar = hr[0][m + before] + hr[0][m + before + 1];
                double ai = hi[0][m + before] + hi[0][m + before + 1];

                re += hr[1][m] * ar + hi[1][m] * ai;
                im += hi[1][m] * ar - hr[1][m] * ai;
            }
        }
    turned = atan2(im, re);
    return turned > half ? -turn_hz : turned < -half ? turn_hz : 0.0;
}

/* How strongly port 0's references of one slot number arrive in the first
   symbol, as the size of their sum. `most` is what it would be if every one of
   them agreed. */
static float reference_power(const struct lte_control_config *cfg, int slot,
                             const struct lte_sib1_work *w, float *most) {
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
    *most = all;
    return hypotf(re, im);
}

/* How well they fit: near 1 when the subframe is the one supposed, and small
   when it is not. */
static float reference_fit(const struct lte_control_config *cfg, int slot,
                           const struct lte_sib1_work *w) {
    float most, power = reference_power(cfg, slot, w, &most);

    return most > 0.0f ? power / most : 0.0f;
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
        int p, q;
        float h0[2], h1[2];

        lte_pair_ports(cfg->ports, *pair, &p, &q);
        lte_pair_channel(w->channel_re[p], w->channel_im[p], a, b, h0);
        lte_pair_channel(w->channel_re[q], w->channel_im[q], a, b, h1);
        /* conj(h0) * ra + h1 * conj(rb), then conj(h0) * rb - h1 * conj(ra) */
        *out++ = h0[0] * re[a] + h0[1] * im[a] + h1[0] * re[b] + h1[1] * im[b];
        *out++ = h0[0] * im[a] - h0[1] * re[a] + h1[1] * re[b] - h1[0] * im[b];
        *out++ = h0[0] * re[b] + h0[1] * im[b] - h1[0] * re[a] - h1[1] * im[a];
        *out++ = h0[0] * im[b] - h0[1] * re[b] - h1[1] * re[a] + h1[0] * im[a];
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

/* What each channel of a subframe is scrambled with. */
static uint32_t cfi_seed(const struct lte_control_config *cfg, int subframe) {
    return (uint32_t)((subframe + 1) * (2 * cfg->pci + 1) * 512 +
                      cfg->pci);
}

static uint32_t control_seed(const struct lte_control_config *cfg,
                             int subframe) {
    return (uint32_t)(subframe * 512 + cfg->pci);
}

static uint32_t data_seed(const struct lte_control_config *cfg, int subframe) {
    return (uint32_t)(LTE_SI_RNTI * 16384u + (unsigned)subframe * 512u +
                      (unsigned)cfg->pci);
}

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
    descramble(cfi_seed(cfg, w->subframe), soft, LTE_CFI_BITS, w->sequence);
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
        int here = lte_data_subcarriers(cfg, w->subframe, cfi, a, symbol,
                                        w->subcarriers);

        element_bits(cfg, w, symbol, w->subcarriers, here, &pair,
                     w->soft + count);
        count += 2 * here;
    }
    descramble(data_seed(cfg, w->subframe), w->soft, count, w->sequence);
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
    double steps, whole;

    /* A recording that began again: nothing says which version is next. */
    if (seconds < c->last_seconds)
        memset(c, 0, sizeof(*c));
    steps = (seconds - c->last_seconds) / 0.010;
    whole = floor(steps + 0.5);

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

/* The control message a block was read by, as it was sent. */
struct sent_message {
    int first, level;            /* control channel elements */
    int region;                  /* how many the subframe has */
    int bit_count;
    uint8_t bits[LTE_DCI_MAX_BITS];
    struct lte_assignment assignment;
};

/* The subframe in the grid, read alone: 1 when a block in it is, and `sent` is
   then how it was announced. What cannot be read is held in `combine`. */
static int read_subframe(const struct lte_control_config *cfg,
                         struct lte_sib1_work *w,
                         struct lte_sib1_combine *combine,
                         struct lte_sib1_block *out,
                         struct sent_message *sent) {
    int first[LTE_COMMON_CANDIDATES], level[LTE_COMMON_CANDIDATES];
    float soft[8 * LTE_BITS_PER_CCE];
    int port, regs, candidates, c, f, n;

    out->status = LTE_SIB1_NO_MESSAGE;
    for (port = 0; port < cfg->ports; port++)
        estimate_channel(cfg, port, w);
    out->cfi = read_cfi(cfg, w, &out->cfi_score);
    regs = lte_control_layout(cfg, out->cfi, w->regs);
    if (!regs)
        return 0;
    lte_gold_sequence(control_seed(cfg, w->subframe), 8 * regs, w->sequence);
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
            struct lte_assignment *a = &sent->assignment;

            sent->first = first[c];
            sent->level = level[c];
            sent->region = regs / LTE_REGS_PER_CCE;
            sent->bit_count = lte_dci_bits((enum lte_dci_format)f, cfg->prb);
            if (!lte_dci_decode(soft, 8 * count, sent->bit_count, LTE_SI_RNTI,
                                sent->bits) ||
                !lte_assignment_parse((enum lte_dci_format)f, sent->bits,
                                      cfg->prb, a))
                continue;
            say_assignment(out, a, level[c]);
            if (read_assignment(cfg, a, w, out)) {
                out->status = LTE_SIB1_READ;
                return 1;
            }
            if (combine)
                keep_assignment(combine, a);
            /* That overwrote the scrambling sequence. */
            lte_gold_sequence(control_seed(cfg, w->subframe), 8 * regs,
                              w->sequence);
        }
    }
    return 0;
}

int lte_sib1_from_grid(const struct lte_control_config *cfg, double seconds,
                       struct lte_sib1_work *w,
                       struct lte_sib1_combine *combine,
                       struct lte_sib1_block *out) {
    struct sent_message sent;

    w->subframe = 5;
    if (combine && !on_grid(combine, seconds))
        combine = NULL;
    if (read_subframe(cfg, w, combine, out, &sent))
        return 1;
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
/* A stronger cell, out of the grid.                                   */
/* ------------------------------------------------------------------ */

/*
 * Take what `bits` make on these elements out of the grid, through the channel
 * in `w`. The elements are in the order they were filled and come in pairs, two
 * bits each. How strongly they were sent is not known, so the size is the one
 * that fits what is there.
 */
static void subtract_bits(const struct lte_control_config *cfg,
                          struct lte_sib1_work *w, const int *symbols,
                          const int *subcarriers, int count, int *pair,
                          const uint8_t *bits) {
    float sent[2 * LTE_MAX_SUBCARRIERS];
    double fit = 0.0, energy = 0.0;
    int n, i;

    for (n = 0; n + 1 < count; n += 2, (*pair)++) {
        int a = subcarriers[n], b = subcarriers[n + 1];
        int p, q;
        float h0[2], h1[2] = {0.0f, 0.0f}, x[4];

        lte_pair_ports(cfg->ports, *pair, &p, &q);
        for (i = 0; i < 4; i++)
            x[i] = (float)(1 - 2 * (int)bits[2 * n + i]);
        lte_pair_channel(w->channel_re[p], w->channel_im[p], a, b, h0);
        if (cfg->ports > 1)
            lte_pair_channel(w->channel_re[q], w->channel_im[q], a, b, h1);
        lte_pair_sent(h0, h1, x, &sent[2 * n]);
    }
    count = n;
    for (n = 0; n < count; n++) {
        fit += sent[2 * n] * w->grid_re[symbols[n]][subcarriers[n]] +
               sent[2 * n + 1] * w->grid_im[symbols[n]][subcarriers[n]];
        energy += sent[2 * n] * sent[2 * n] + sent[2 * n + 1] * sent[2 * n + 1];
    }
    if (!(energy > 0.0))
        return;
    fit /= energy;
    for (n = 0; n < count; n++) {
        w->grid_re[symbols[n]][subcarriers[n]] -= (float)(fit * sent[2 * n]);
        w->grid_im[symbols[n]][subcarriers[n]] -=
            (float)(fit * sent[2 * n + 1]);
    }
}

/* Element groups, four elements and eight bits each, no more than four control
   channel elements of them. */
static void subtract_groups(const struct lte_control_config *cfg,
                            struct lte_sib1_work *w, const struct lte_reg *regs,
                            int count, const uint8_t *bits) {
    int symbols[4 * 4 * LTE_REGS_PER_CCE], places[4 * 4 * LTE_REGS_PER_CCE];
    int n, pair = 0;

    for (n = 0; n < 4 * count; n++) {
        symbols[n] = regs[n / 4].symbol;
        places[n] = regs[n / 4].subcarrier[n % 4];
    }
    subtract_bits(cfg, w, symbols, places, 4 * count, &pair, bits);
}

static void subtract_cfi(const struct lte_control_config *cfg, int cfi,
                         struct lte_sib1_work *w) {
    struct lte_reg regs[4];
    uint8_t bits[LTE_CFI_BITS];
    int first[4], n;

    lte_cfi_groups(cfg, first);
    for (n = 0; n < 4; n++)
        lte_reg_at(cfg, 0, first[n], &regs[n]);
    lte_cfi_codeword(cfi, bits);
    lte_gold_sequence(cfi_seed(cfg, w->subframe), LTE_CFI_BITS, w->sequence);
    for (n = 0; n < LTE_CFI_BITS; n++)
        bits[n] ^= w->sequence[n];
    subtract_groups(cfg, w, regs, 4, bits);
}

/* A message sent on eight elements can read from the first four, so the four
   after those are tried too. Each half has a size of its own, and a second half
   that was not sent fits next to nothing. */
static void subtract_control(const struct lte_control_config *cfg,
                             const struct sent_message *sent,
                             struct lte_sib1_work *w) {
    enum { HALF = 4 * LTE_REGS_PER_CCE };
    uint8_t bits[8 * LTE_BITS_PER_CCE];
    int from = sent->first * LTE_REGS_PER_CCE;
    int level = sent->first % 8 == 0 && sent->first + 8 <= sent->region
                    ? 8 : sent->level;
    int count = level * LTE_REGS_PER_CCE, n;

    lte_dci_encode(sent->bits, sent->bit_count, LTE_SI_RNTI, bits, 8 * count);
    lte_gold_sequence(control_seed(cfg, w->subframe), 8 * (from + count),
                      w->sequence);
    for (n = 0; n < 8 * count; n++)
        bits[n] ^= w->sequence[8 * from + n];
    for (n = 0; n < count; n += HALF)
        subtract_groups(cfg, w, &w->regs[from + n], HALF, bits + 8 * n);
}

/* The block itself, coded again. A symbol at a time: those that carry
   reference signals may be sent at another strength. */
static void subtract_block(const struct lte_control_config *cfg,
                           const struct lte_assignment *a,
                           const struct lte_sib1_block *block,
                           struct lte_sib1_work *w) {
    uint8_t whole[LTE_TURBO_MAX_K] = {0};
    uint8_t d[3][LTE_TURBO_MAX_K + LTE_TURBO_TAIL];
    uint8_t bits[2 * LTE_SUBFRAME_SYMBOLS * LTE_MAX_SUBCARRIERS];
    int symbols[LTE_MAX_SUBCARRIERS];
    struct lte_rm_plan plan;
    unsigned int parity = lte_crc24a(block->bits, block->bit_count);
    int symbol, n, count = 0, pair = 0;

    if (!transport_plan(a, &plan))
        return;
    memcpy(whole + plan.fillers, block->bits, (size_t)block->bit_count);
    for (n = 0; n < 24; n++)
        whole[plan.fillers + block->bit_count + n] =
            (uint8_t)((parity >> (23 - n)) & 1u);
    lte_turbo_encode(whole, plan.k, d[0], d[1], d[2]);
    for (symbol = 0; symbol < LTE_SUBFRAME_SYMBOLS; symbol++)
        count += 2 * lte_data_subcarriers(cfg, w->subframe, block->cfi, a,
                                          symbol, w->subcarriers);
    lte_rate_match(&plan, block->redundancy, d[0], d[1], d[2], bits, count);
    lte_gold_sequence(data_seed(cfg, w->subframe), count, w->sequence);
    for (n = 0; n < count; n++)
        bits[n] ^= w->sequence[n];
    for (symbol = count = 0; symbol < LTE_SUBFRAME_SYMBOLS; symbol++) {
        int here = lte_data_subcarriers(cfg, w->subframe, block->cfi, a,
                                        symbol, w->subcarriers);

        for (n = 0; n < here; n++)
            symbols[n] = symbol;
        subtract_bits(cfg, w, symbols, w->subcarriers, here, &pair,
                      bits + count);
        count += 2 * here;
    }
}

static void subtract_references(const struct lte_control_config *cfg,
                                struct lte_sib1_work *w) {
    int port, symbol, m;

    for (port = 0; port < cfg->ports; port++)
        for (symbol = 0; symbol < LTE_SUBFRAME_SYMBOLS; symbol++) {
            float pr[2 * LTE_MAX_PRB], pi[2 * LTE_MAX_PRB];
            int first, count = lte_crs_wide(cfg->pci, cfg->prb,
                                            2 * w->subframe + symbol / 7,
                                            symbol % 7, port, &first, pr, pi);

            for (m = 0; m < count; m++) {
                int k = first + 6 * m;
                float hr = w->channel_re[port][k], hi = w->channel_im[port][k];

                w->grid_re[symbol][k] -= hr * pr[m] - hi * pi[m];
                w->grid_im[symbol][k] -= hr * pi[m] + hi * pr[m];
            }
        }
}

/* The strongest of the others in this subframe, when it is stronger than `cfg`.
   It is their power that says so and not how well they fit: a weak cell's
   references fit best where a strong one sends nothing. */
static const struct lte_control_config *
stronger_cell(const struct lte_control_config *cfg,
              const struct lte_sib1_others *others,
              const struct lte_sib1_work *w) {
    const struct lte_control_config *best = NULL;
    /* One they are not in, which a cell keeping another time may be in. */
    int slot = 2 * w->subframe, wrong = slot ? 0 : 10;
    float all, most = reference_power(cfg, slot, w, &all);
    int n;

    for (n = 0; others && n < others->count; n++) {
        const struct lte_control_config *other = &others->cell[n];
        float power;

        if (other->prb != cfg->prb || other->pci == cfg->pci ||
            !lte_control_config_valid(other))
            continue;
        power = reference_power(other, slot, w, &all);
        if (power > most && power > reference_power(other, wrong, w, &all)) {
            most = power;
            best = other;
        }
    }
    return best;
}

/* One subframe of the samples. */
struct subframe {
    const float *i, *q;
    int factor;
    double rate;
};

/* Put it in the grid at the frequency `cfg` is sent on, starting from one that
   is near. Returns that frequency. */
static double tune_grid(const struct subframe *at,
                        const struct lte_control_config *cfg, double offset,
                        struct lte_sib1_work *w) {
    double wrap;

    offset += reference_offset(cfg, w);
    read_grid(at->i, at->q, at->factor, offset, at->rate, cfg->prb, w);
    wrap = slot_wrap(cfg, w);
    if (wrap != 0.0) {
        offset += wrap;
        read_grid(at->i, at->q, at->factor, offset, at->rate, cfg->prb, w);
    }
    return offset;
}

/*
 * Read a stronger cell and take it out of the grid, all of it that lies on the
 * message wanted: two cells of one operator send theirs at the same time in the
 * same blocks. Only once its message has been read is it known to be there, in
 * this subframe and at this time. Returns 0, with the grid spoiled, when it
 * does not read.
 */
static int remove_cell(const struct subframe *at,
                       const struct lte_control_config *cfg, double *offset,
                       struct lte_sib1_work *w) {
    struct sent_message sent;
    struct lte_sib1_block block;
    double tuned = tune_grid(at, cfg, *offset, w);

    memset(&block, 0, sizeof(block));
    if (!read_subframe(cfg, w, NULL, &block, &sent))
        return 0;
    subtract_cfi(cfg, block.cfi, w);
    subtract_control(cfg, &sent, w);
    subtract_block(cfg, &sent.assignment, &block, w);
    subtract_references(cfg, w);
    *offset = tuned;
    return 1;
}

/*
 * The subframe into the grid, with a stronger cell taken out when there is one
 * that reads. Returns 1 then: two cells side by side share their frequency and
 * their time to within what a grid forgives, so what is left is read where it
 * is. 0 leaves the subframe as it came, still to be tuned.
 */
static int clear_grid(const struct subframe *at,
                      const struct lte_control_config *cfg,
                      const struct lte_sib1_others *others, double *offset,
                      struct lte_sib1_work *w) {
    const struct lte_control_config *stronger;

    read_grid(at->i, at->q, at->factor, *offset, at->rate, cfg->prb, w);
    stronger = stronger_cell(cfg, others, w);
    if (!stronger)
        return 0;
    if (remove_cell(at, stronger, offset, w))
        return 1;
    read_grid(at->i, at->q, at->factor, *offset, at->rate, cfg->prb, w);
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

int lte_sib1_find(const struct lte_sib1_samples *in,
                  const struct lte_control_config *cfg,
                  const struct lte_sib1_others *others,
                  double frequency_offset_hz, struct lte_sib1_work *w,
                  struct lte_sib1_combine *combine,
                  struct lte_sib1_block *out) {
    int factor;
    size_t narrow, length;
    long primary, start;

    if (!in || !in->i || !in->q || !w || !out ||
        !lte_control_config_valid(cfg))
        return -1;
    memset(out, 0, sizeof(*out));
    factor = lte_rate_multiple(in->rate);
    if (factor < lte_rate_factor(cfg->prb))
        return -1;
    length = (size_t)LTE_SUBFRAME_SAMPLES * (size_t)factor;
    narrow = lte_decimate(in->i, in->q, in->count, factor,
                          w->narrow_i, w->narrow_q, LTE_SIB1_NARROW_MAX);
    primary = find_primary(w->narrow_i, w->narrow_q, narrow, cfg->pci,
                           frequency_offset_hz);
    if (primary < 0)
        return 0;

    /* Subframes 0 and 5 look alike to the primary sequence, and their
       reference signals do not. A failure in one subframe 5 leaves whatever
       the best of them reached in `out`. */
    for (start = (primary - LTE_PSS_USEFUL_OFFSET) * factor;
         start < 0 || (size_t)start + length <= in->count;
         start += LTE_HALF_FRAME_SAMPLES * factor) {
        struct lte_sib1_block was = *out;
        struct subframe at;
        double offset = frequency_offset_hz;

        if (start < 0)
            continue;
        at.i = in->i + start;
        at.q = in->q + start;
        at.factor = factor;
        at.rate = in->rate;
        w->subframe = 5;
        if (!clear_grid(&at, cfg, others, &offset, w)) {
            if (reference_fit(cfg, 2 * w->subframe, w) <=
                reference_fit(cfg, 0, w))
                continue;
            offset = tune_grid(&at, cfg, offset, w);
        }
        out->subframes++;
        out->subframe_start = (size_t)start;
        out->frequency_offset_hz = offset;
        if (lte_sib1_from_grid(cfg, in->started_at + start / in->rate, w,
                               combine, out))
            return 1;
        if (was.status > out->status) {
            was.subframes = out->subframes;
            *out = was;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* The other system information.                                       */
/* ------------------------------------------------------------------ */

/* The recordings a stream is made of are a second and more apart in it. */
#define BREAK_SECONDS 1.0

int lte_si_clock_set(struct lte_si_clock *clock,
                     const struct lte_sib1_samples *in,
                     const struct lte_sib1_block *block) {
    int turn;

    for (turn = 0; turn < 4 && version_order[turn] != block->redundancy; turn++)
        ;
    clock->set = turn < 4;
    clock->began = (double)in->first_pair + (double)block->subframe_start -
                   0.001 * in->rate * (20 * turn + 5);
    clock->heard = in->first_pair;
    return clock->set;
}

void lte_si_clock_follow(struct lte_si_clock *clock,
                         const struct lte_sib1_samples *in) {
    if (in->first_pair < clock->heard ||
        (double)(in->first_pair - clock->heard) > BREAK_SECONDS * in->rate)
        clock->set = 0;
    clock->heard = in->first_pair;
}

/* How far into eight frames the samples begin, in subframes. */
static double into_eight(const struct lte_si_clock *clock,
                         const struct lte_sib1_samples *in) {
    double into = fmod(((double)in->first_pair - clock->began) /
                       (0.001 * in->rate), LTE_SI_SUBFRAMES);

    return into < 0.0 ? into + LTE_SI_SUBFRAMES : into;
}

int lte_si_any_wanted(const struct lte_sib1_samples *in,
                      const struct lte_si_clock *clock,
                      const uint8_t wanted[LTE_SI_SUBFRAMES]) {
    double from = into_eight(clock, in);
    int at = (int)floor(from);
    int last = (int)ceil(from + 1e3 * (double)in->count / in->rate);

    for (; at < last; at++)
        if (wanted[at % LTE_SI_SUBFRAMES])
            return 1;
    return 0;
}

/* The primary sequence comes every five subframes. This far from where the
   clock has it, in samples at 1.92 MS/s, is another cell's or none at all: it
   is less than a cyclic prefix, and a clock 30 ppm out needs half of it from
   one window to the next. */
#define CLOCK_SLACK 8

/* The start of the first whole subframe, and which of the eighty it is. */
static long first_subframe(const struct lte_sib1_samples *in,
                           struct lte_si_clock *clock, long primary,
                           int factor, int *number) {
    double length = LTE_SUBFRAME_SAMPLES * (double)factor;
    double into = into_eight(clock, in);
    double start, apart;
    int from;

    *number = (int)ceil(into);
    start = (*number - into) * length;
    if (primary < 0)
        return lround(start);
    apart = (double)(primary - LTE_PSS_USEFUL_OFFSET) * factor - start;
    from = (int)floor(apart / length + 0.5);
    apart -= from * length;
    if ((*number + from) % 5 == 0 && fabs(apart) <= CLOCK_SLACK * factor) {
        clock->began += apart;
        start += apart;
        if (start < 0.0) {
            start += length;
            ++*number;
        }
    }
    return lround(start);
}

static void try_subframe(const struct subframe *at,
                         const struct lte_control_config *cfg,
                         const struct lte_sib1_others *others, double offset,
                         int number, struct lte_sib1_work *w,
                         struct lte_si_found *found) {
    struct lte_sib1_block *block = &found->block[found->count];
    struct sent_message sent;

    if (found->count == LTE_SI_FOUND_MAX)
        return;
    w->subframe = number;
    if (!clear_grid(at, cfg, others, &offset, w))
        offset = tune_grid(at, cfg, offset, w);
    found->tried++;
    memset(block, 0, sizeof(*block));
    block->frequency_offset_hz = offset;
    if (read_subframe(cfg, w, NULL, block, &sent))
        found->count++;
    else if (block->status == LTE_SIB1_BAD_PARITY)
        found->bad_parity++;
}

int lte_si_find(const struct lte_sib1_samples *in,
                const struct lte_control_config *cfg,
                const struct lte_sib1_others *others,
                double frequency_offset_hz, struct lte_si_clock *clock,
                const uint8_t wanted[LTE_SI_SUBFRAMES],
                struct lte_sib1_work *w, struct lte_si_found *found) {
    struct subframe at;
    int factor = in ? lte_rate_multiple(in->rate) : 0, number;
    size_t length = (size_t)LTE_SUBFRAME_SAMPLES * (size_t)factor, narrow;
    long start;

    memset(found, 0, sizeof(*found));
    if (!factor || !clock->set || !lte_control_config_valid(cfg) ||
        factor < lte_rate_factor(cfg->prb))
        return -1;
    if (!lte_si_any_wanted(in, clock, wanted))
        return 0;
    narrow = lte_decimate(in->i, in->q, in->count, factor,
                          w->narrow_i, w->narrow_q, LTE_SIB1_NARROW_MAX);
    start = first_subframe(in, clock,
                           find_primary(w->narrow_i, w->narrow_q, narrow,
                                        cfg->pci, frequency_offset_hz),
                           factor, &number);
    at.factor = factor;
    at.rate = in->rate;

    /* The one the samples begin in, if the rest of it was kept. */
    if (w->edge.count && w->edge.pci == cfg->pci &&
        w->edge.next == in->first_pair &&
        w->edge.count + in->count >= length) {
        size_t rest = length - w->edge.count;

        memcpy(w->edge.i + w->edge.count, in->i, rest * sizeof(*in->i));
        memcpy(w->edge.q + w->edge.count, in->q, rest * sizeof(*in->q));
        at.i = w->edge.i;
        at.q = w->edge.q;
        try_subframe(&at, cfg, others, frequency_offset_hz,
                     (number + 9) % 10, w, found);
    }
    w->edge.count = 0;
    for (; (size_t)start + length <= in->count;
         start += (long)length, number++) {
        if (!wanted[number % LTE_SI_SUBFRAMES])
            continue;
        at.i = in->i + start;
        at.q = in->q + start;
        try_subframe(&at, cfg, others, frequency_offset_hz, number % 10, w,
                     found);
    }
    /* A cell's messages keep their place among the blocks: 640 ms are 75 of
       them, or 150. One that a block ends in would be cut every time. */
    if ((size_t)start < in->count && wanted[number % LTE_SI_SUBFRAMES]) {
        w->edge.count = in->count - (size_t)start;
        w->edge.next = in->first_pair + in->count;
        w->edge.pci = cfg->pci;
        memcpy(w->edge.i, in->i + start, w->edge.count * sizeof(*in->i));
        memcpy(w->edge.q, in->q + start, w->edge.count * sizeof(*in->q));
    }
    return found->count > 0;
}

size_t lte_narrow_add(struct lte_narrow_run *run,
                      const struct lte_sib1_samples *in) {
    /* Half a sample of the narrow grid: anything more is a gap or a jump. */
    if (run->taken ||
        fabs(in->started_at - run->ended_at) > 0.5 / LTE_SAMPLE_RATE_HZ)
        run->count = 0;
    run->count += lte_decimate(in->i, in->q, in->count,
                               lte_rate_multiple(in->rate),
                               run->i + run->count, run->q + run->count,
                               LTE_SIB1_NARROW_MAX - run->count);
    run->ended_at = in->started_at + (double)in->count / in->rate;
    run->taken = run->count >= LTE_NARROW_ENOUGH;
    return run->taken ? run->count : 0;
}
