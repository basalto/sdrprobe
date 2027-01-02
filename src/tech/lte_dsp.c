#include "tech/lte_dsp.h"

#include "core/hertz.h"
#include "tech/lte_gold.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/*
 * The two gates, and why the second one carries the weight.
 *
 * The place is chosen over the whole block, and the peak is the strongest
 * half-frame there. In noise that is still a maximum over a dozen, so it
 * reaches further than intuition suggests: 0.341 over 200 whole blocks, and
 * 0.378 over as many of 10 ms. The weakest of 1035 blocks on air whose
 * broadcast read came to 0.321, so nothing separates the two and this is low
 * on purpose:
 * passing it means a candidate worth taking to the secondary sequence, not a
 * cell. Nothing is claimed on the strength of it alone.
 */
#define LTE_PSS_MIN_CORRELATION 0.30f

/*
 * And past this there is little noise on it, which is when a cell can fail to
 * clear a runner-up that is only its own echo, or its twin's (sss_try). At
 * 2640 MHz, where that happens, it reads 0.8 to 1.0. Noise, and what one cell
 * leaves under another's root, reads 0.3 to 0.5.
 */
#define LTE_PSS_LITTLE_NOISE 0.65f

/*
 * The secondary sequence is where a cell is actually claimed, and it is a far
 * harder test to pass by accident: 336 candidates, and the winner has to beat
 * the 335 others by this factor.
 *
 * A factor and not a score, because what a score is worth depends on how much
 * was added up. Until 2026-12-29 this was a floor of 0.45 and a margin of
 * 0.12, set for the six or seven symbols one half of the frame gives. Over the
 * thirteen a block holds, a readable cell among neighbours came to 0.32 to
 * 0.44, in the right place, and was refused.
 *
 * Measured from both ends (.scratch/lte-operator-attribution/issues/04): in 277
 * blocks without LTE -- noise, and the GSM, Mode S, TETRA, FM and bare carrier
 * captures -- the factor never passed 1.244.
 * Of the 676 LTE blocks whose broadcast could be read, 660 pass 1.3.
 *
 * Chance reaches further over fewer symbols: 1.51 over two and 1.34 over five.
 * What it reaches above 1 falls with the square root of how many there are, so
 * the factor does too, and is 1.3 at thirteen.
 */
#define LTE_SSS_EXCESS 1.08f
static float sss_min_ratio(int symbols) {
    return 1.0f + LTE_SSS_EXCESS / sqrtf((float)symbols);
}

/* ------------------------------------------------------------------ */
/* The FFT, hand-written and self-contained (ADR-0003).                */
/* ------------------------------------------------------------------ */

/* The turning factors of a forward transform, one stage after another: the
   stage that joins pairs of `half` has its own `half` of them, from `half` on.
   Reading them in order is what lets a compiler do several at a time. */
static void fft_turns(int size, float *turn_re, float *turn_im) {
    int half, k;
    for (half = 1; half < size; half *= 2) {
        for (k = 0; k < half; k++) {
            turn_re[half + k] = (float)cos(M_PI * k / half);
            turn_im[half + k] = (float)-sin(M_PI * k / half);
        }
    }
}

/* The transform itself, not divided by its size. Handed the two parts the
   other way round it is the inverse. */
static void fft_run(float *re, float *im, int size,
                    const float *turn_re, const float *turn_im) {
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
    /* The first two stages at once: they turn by nothing and by a quarter,
       which needs no multiplying, and are too short to loop over. */
    for (i = 0; i + 4 <= size; i += 4) {
        float ar = re[i] + re[i + 1], ai = im[i] + im[i + 1];
        float br = re[i] - re[i + 1], bi = im[i] - im[i + 1];
        float cr = re[i + 2] + re[i + 3], ci = im[i + 2] + im[i + 3];
        float dr = re[i + 2] - re[i + 3], di = im[i + 2] - im[i + 3];
        re[i] = ar + cr;     im[i] = ai + ci;
        re[i + 1] = br + di; im[i + 1] = bi - dr;
        re[i + 2] = ar - cr; im[i + 2] = ai - ci;
        re[i + 3] = br - di; im[i + 3] = bi + dr;
    }
    for (length = 8; length <= size; length *= 2) {
        int half = length / 2;
        const float *wr = turn_re + half, *wi = turn_im + half;
        for (i = 0; i < size; i += length) {
            float *restrict ar = re + i, *restrict ai = im + i;
            float *restrict br = re + i + half, *restrict bi = im + i + half;
            for (k = 0; k < half; k++) {
                float tr = br[k] * wr[k] - bi[k] * wi[k];
                float ti = br[k] * wi[k] + bi[k] * wr[k];
                br[k] = ar[k] - tr;
                bi[k] = ai[k] - ti;
                ar[k] += tr;
                ai[k] += ti;
            }
        }
    }
}

void lte_fft_plan_make(struct lte_fft_plan *plan, int size) {
    plan->size = size >= 4 && size <= LTE_FFT_MAX ? size : 0;
    fft_turns(plan->size, plan->turn_re, plan->turn_im);
}

void lte_fft_planned(const struct lte_fft_plan *plan, float *re, float *im,
                     int inverse) {
    int i;

    if (!plan->size)
        return;
    fft_run(inverse ? im : re, inverse ? re : im, plan->size, plan->turn_re,
            plan->turn_im);
    for (i = 0; inverse && i < plan->size; i++) {
        re[i] /= (float)plan->size;
        im[i] /= (float)plan->size;
    }
}

void lte_fft(float *re, float *im, int size, int inverse) {
    struct lte_fft_plan plan;

    lte_fft_plan_make(&plan, size);
    lte_fft_planned(&plan, re, im, inverse);
}

int lte_subcarrier_bin(int subcarrier) {
    if (subcarrier >= 0)
        return subcarrier % LTE_FFT_SIZE;
    return LTE_FFT_SIZE + (subcarrier % LTE_FFT_SIZE);
}

void lte_symbol_fft(const float *i_samples, const float *q_samples,
                    float *real_out, float *imag_out) {
    int n;
    for (n = 0; n < LTE_FFT_SIZE; n++) {
        real_out[n] = i_samples[n];
        imag_out[n] = q_samples[n];
    }
    lte_fft(real_out, imag_out, LTE_FFT_SIZE, 0);
}

/* The same, with a frequency offset taken out first. The rotation is measured
   from `origin` rather than from the start of the symbol, so two symbols of
   the same block come out with a consistent phase between them -- which is
   what lets SSS be detected against PSS, and the reference signals of one
   symbol equalise the next. */
static void symbol_fft_corrected(const float *i_samples, const float *q_samples,
                                 size_t start, size_t origin,
                                 double offset_hz, double sample_rate,
                                 float *real_out, float *imag_out) {
    double step = -2.0 * M_PI * offset_hz / sample_rate;
    int n;
    for (n = 0; n < LTE_FFT_SIZE; n++) {
        double phase = step * (double)(start + (size_t)n - origin);
        float cr = (float)cos(phase);
        float ci = (float)sin(phase);
        float ir = i_samples[start + (size_t)n];
        float qi = q_samples[start + (size_t)n];
        real_out[n] = ir * cr - qi * ci;
        imag_out[n] = ir * ci + qi * cr;
    }
    lte_fft(real_out, imag_out, LTE_FFT_SIZE, 0);
}


/* ------------------------------------------------------------------ */
/* EARFCN <-> frequency.                                              */
/* ------------------------------------------------------------------ */

/*
 * FDD downlink allocations, lowest EARFCN first and non-overlapping, as
 * 36.101 Table 5.7.3-1 numbers them. Bands 1, 3 and 7 are here although an
 * R820T tuner tops out below them: a caller holding an EARFCN deserves the
 * frequency it names, and whether the receiver can hear it is a separate
 * question the band plan and the tuner answer.
 *
 * Band 28 is cut short here, and deliberately. 3GPP runs it to EARFCN 27659,
 * 803 MHz, which overlaps band 20 from 791 MHz up -- one frequency, two
 * channel numbers, and no way for a reverse lookup to say which was meant.
 * Europe never allocated that overlap: the APT700 arrangement stops the
 * downlink at 788 MHz, which is EARFCN 27509, and that is what band_plan.c
 * records for Portugal too. The channels above it are absent rather than
 * wrong, the same position the band plan takes.
 */
static const struct lte_band bands[] = {
    {  1,     0,   599, 2110000000.0, "2100 MHz" },
    {  3,  1200,  1949, 1805000000.0, "1800 MHz" },
    {  7,  2750,  3449, 2620000000.0, "2600 MHz" },
    {  8,  3450,  3799,  925000000.0, "900 MHz" },
    { 20,  6150,  6449,  791000000.0, "800 MHz" },
    { 28, 27210, 27509,  758000000.0, "700 MHz" }
};

int lte_band_count(void) {
    return (int)(sizeof(bands) / sizeof(bands[0]));
}

const struct lte_band *lte_band_for_number(int number) {
    int i;
    for (i = 0; i < lte_band_count(); i++)
        if (lte_band_at(i)->band == number)
            return lte_band_at(i);
    return NULL;
}

int lte_bands_reachable(double lower_hz, double upper_hz, int *out, int max) {
    int i, count = 0;

    int all[LTE_BANDS_MAX];

    if (!out || max <= 0 || !(upper_hz > lower_hz))
        return 0;
    /* The table is in band-number order; a picker wants frequency order, and
       the two differ -- 1, 3, 7, 8, 20, 28 against 758, 791, 925, 1805, 2110,
       2620 MHz. Insertion into the answer keeps it ascending without sorting
       the table, which other callers index by band number. */
    for (i = 0; i < lte_band_count(); i++) {
        const struct lte_band *b = lte_band_at(i);
        double low, high;
        int j, at;

        if (!b)
            continue;
        low = b->downlink_low_hz;
        high = low + (double)(b->earfcn_high - b->earfcn_low) * 100000.0;
        if (low < lower_hz || high > upper_hz)
            continue;               /* not end to end */
        if (count >= (int)(sizeof all / sizeof all[0]))
            break;
        for (at = 0; at < count; at++)
            if (lte_band_for_number(all[at])->downlink_low_hz > low)
                break;
        for (j = count; j > at; j--)
            all[j] = all[j - 1];
        all[at] = b->band;
        count++;
    }
    /*
     * **Sort first, truncate second.** Filling the caller's array directly
     * and stopping at `max` keeps whichever bands the *table* happened to
     * list first, so a caller with room for one got band 8 rather than band
     * 28 -- a silent dependence on an ordering this function exists to
     * replace. The check caught it on its first run.
     */
    if (count > max)
        count = max;
    for (i = 0; i < count; i++)
        out[i] = all[i];
    return count;
}

const struct lte_band *lte_band_at(int index) {
    if (index < 0 || index >= lte_band_count())
        return NULL;
    return &bands[index];
}

const struct lte_band *lte_band_for_earfcn(unsigned int earfcn) {
    int i;
    for (i = 0; i < lte_band_count(); i++)
        if (earfcn >= bands[i].earfcn_low && earfcn <= bands[i].earfcn_high)
            return &bands[i];
    return NULL;
}

int lte_earfcn_downlink_hz(unsigned int earfcn, hertz *frequency_hz) {
    const struct lte_band *band = lte_band_for_earfcn(earfcn);
    if (!band || !frequency_hz)
        return 0;
    *frequency_hz = hertz_of(band->downlink_low_hz +
                             100000.0 * (double)(earfcn - band->earfcn_low));
    return 1;
}

int lte_earfcn_for_hz(double hz) {
    int i;
    for (i = 0; i < lte_band_count(); i++) {
        const struct lte_band *band = &bands[i];
        double span = 100000.0 * (double)(band->earfcn_high - band->earfcn_low);
        double steps;
        long index;
        if (hz < band->downlink_low_hz - 50000.0 ||
            hz > band->downlink_low_hz + span + 50000.0)
            continue;
        steps = (hz - band->downlink_low_hz) / 100000.0;
        index = (long)floor(steps + 0.5);
        if (index < 0)
            index = 0;
        if (index > (long)(band->earfcn_high - band->earfcn_low))
            index = (long)(band->earfcn_high - band->earfcn_low);
        return (int)(band->earfcn_low + (unsigned int)index);
    }
    return 0;
}


/* ------------------------------------------------------------------ */
/* The synchronisation sequences.                                     */
/* ------------------------------------------------------------------ */

/*
 * Zadoff-Chu roots for N_ID_2 = 0, 1, 2 (36.211 section 6.11.1.1).
 *
 * The sign of the exponent below is not a matter of taste, and getting it
 * wrong is close to invisible. Conjugating a Zadoff-Chu sequence of this
 * length turns root u into root 63 - u, and 63 - 29 = 34: roots 29 and 34 are
 * each other's conjugate. A detector built on the conjugated sequences
 * therefore still finds every cell, still reports a sharp correlation and a
 * coherent channel -- and quietly swaps N_ID_2 1 with N_ID_2 2, while making
 * N_ID_2 0 invisible, because 63 - 25 = 38 is not a root any cell uses.
 *
 * A synthetic round trip cannot catch that: the generator and the detector
 * conjugate together and agree perfectly.
 *
 * The sign below is NEGATIVE, and that is not a judgement call -- it is
 * 36.211 and it is srsRAN's lib/src/phy/sync/pss.c, which reads
 *
 *     const float root_value[] = {25.0, 29.0, 34.0};
 *     root_idx = N_id_2;
 *     int sign = -1;
 *     arg = sign * M_PI * root_value[root_idx] * (i * (i + 1)) / 63.0;
 *
 * It has been flipped once already, on the strength of the secondary sequence
 * disagreeing with it, and that was the wrong end to move: the disagreement
 * was real but the secondary detector was the one at fault. Do not flip it
 * again to make something downstream agree. See
 * .scratch/lte-cell-search/issues/04-the-conjugated-primary-sequence.md.
 */
static const int pss_roots[LTE_N_ID_2_COUNT] = { 25, 29, 34 };

void lte_pss_sequence(int n_id_2, float *real, float *imag) {
    int u, n;
    if (n_id_2 < 0 || n_id_2 >= LTE_N_ID_2_COUNT)
        return;
    u = pss_roots[n_id_2];
    for (n = 0; n < LTE_SYNC_SUBCARRIERS; n++) {
        /* The length-63 sequence with its middle element punctured, which is
           what the change of argument at n = 31 amounts to: the element that
           would land on the unused DC subcarrier is skipped rather than
           moved. */
        double m = (n < 31) ? (double)n * (double)(n + 1)
                            : (double)(n + 1) * (double)(n + 2);
        double phase = -M_PI * (double)u * m / 63.0;
        real[n] = (float)cos(phase);
        imag[n] = (float)sin(phase);
    }
}

/* The physical subcarrier a synchronisation-sequence element sits on: 31
   either side of DC, which is skipped. */
static int sync_subcarrier(int n) {
    return (n < 31) ? n - 31 : n - 30;
}

/* The three length-31 m-sequences of 36.211 section 6.11.2.1, as +-1. */
static void sss_base_sequences(int *s, int *c, int *z) {
    int x[31];
    int i;

    x[0] = 0; x[1] = 0; x[2] = 0; x[3] = 0; x[4] = 1;
    for (i = 0; i < 26; i++)
        x[i + 5] = (x[i + 2] + x[i]) % 2;
    for (i = 0; i < 31; i++)
        s[i] = 1 - 2 * x[i];

    x[0] = 0; x[1] = 0; x[2] = 0; x[3] = 0; x[4] = 1;
    for (i = 0; i < 26; i++)
        x[i + 5] = (x[i + 3] + x[i]) % 2;
    for (i = 0; i < 31; i++)
        c[i] = 1 - 2 * x[i];

    x[0] = 0; x[1] = 0; x[2] = 0; x[3] = 0; x[4] = 1;
    for (i = 0; i < 26; i++)
        x[i + 5] = (x[i + 4] + x[i + 2] + x[i + 1] + x[i]) % 2;
    for (i = 0; i < 31; i++)
        z[i] = 1 - 2 * x[i];
}

/* N_ID_1 -> the two cyclic shifts, the closed form of 36.211 table
   6.11.2.1-1. */
static void sss_shifts(int n_id_1, int *m0, int *m1) {
    int q_prime = n_id_1 / 30;
    int q = (n_id_1 + q_prime * (q_prime + 1) / 2) / 30;
    int m_prime = n_id_1 + q * (q + 1) / 2;
    *m0 = m_prime % 31;
    *m1 = (*m0 + m_prime / 31 + 1) % 31;
}

void lte_sss_sequence(int n_id_1, int n_id_2, int subframe5, float *values) {
    int s[31], c[31], z[31];
    int m0, m1, n;

    if (n_id_1 < 0 || n_id_1 >= LTE_N_ID_1_COUNT ||
        n_id_2 < 0 || n_id_2 >= LTE_N_ID_2_COUNT)
        return;

    sss_base_sequences(s, c, z);
    sss_shifts(n_id_1, &m0, &m1);

    for (n = 0; n < 31; n++) {
        int s0 = s[(n + m0) % 31];
        int s1 = s[(n + m1) % 31];
        int c0 = c[(n + n_id_2) % 31];
        int c1 = c[(n + n_id_2 + 3) % 31];
        int z0 = z[(n + (m0 % 8)) % 31];
        int z1 = z[(n + (m1 % 8)) % 31];
        if (!subframe5) {
            values[2 * n] = (float)(s0 * c0);
            values[2 * n + 1] = (float)(s1 * c1 * z0);
        } else {
            values[2 * n] = (float)(s1 * c0);
            values[2 * n + 1] = (float)(s0 * c1 * z1);
        }
    }
}


/* ------------------------------------------------------------------ */
/* PSS detection.                                                     */
/* ------------------------------------------------------------------ */

struct pss_reference {
    float re[LTE_FFT_SIZE];
    float im[LTE_FFT_SIZE];
    double half_energy[2];
};

/* The time-domain PSS: the sequence laid on its subcarriers and transformed
   back. This is the waveform a cell actually radiates in that symbol, so
   correlating against it is correlating against the transmission rather than
   against an idea of it. */
static void pss_reference_build(int n_id_2, struct pss_reference *reference) {
    float grid_re[LTE_FFT_SIZE], grid_im[LTE_FFT_SIZE];
    float seq_re[LTE_SYNC_SUBCARRIERS], seq_im[LTE_SYNC_SUBCARRIERS];
    int n;

    memset(grid_re, 0, sizeof(grid_re));
    memset(grid_im, 0, sizeof(grid_im));
    lte_pss_sequence(n_id_2, seq_re, seq_im);
    for (n = 0; n < LTE_SYNC_SUBCARRIERS; n++) {
        int bin = lte_subcarrier_bin(sync_subcarrier(n));
        grid_re[bin] = seq_re[n];
        grid_im[bin] = seq_im[n];
    }
    lte_fft(grid_re, grid_im, LTE_FFT_SIZE, 1);

    reference->half_energy[0] = 0.0;
    reference->half_energy[1] = 0.0;
    for (n = 0; n < LTE_FFT_SIZE; n++) {
        reference->re[n] = grid_re[n];
        reference->im[n] = grid_im[n];
        reference->half_energy[n < LTE_FFT_SIZE / 2 ? 0 : 1] +=
            (double)grid_re[n] * grid_re[n] + (double)grid_im[n] * grid_im[n];
    }
}

/* One root against the samples at one alignment, each half of the symbol on
   its own. */
struct pss_halves {
    double re[2], im[2], energy[2];
};
static void pss_correlate(const float *i_samples, const float *q_samples,
                          size_t start, const struct pss_reference *ref,
                          struct pss_halves *out) {
    int half, n;
    for (half = 0; half < 2; half++) {
        double cr = 0.0, ci = 0.0, energy = 0.0;
        int from = half * (LTE_FFT_SIZE / 2);
        int to = from + LTE_FFT_SIZE / 2;
        for (n = from; n < to; n++) {
            float xr = i_samples[start + (size_t)n];
            float xi = q_samples[start + (size_t)n];
            cr += (double)xr * ref->re[n] + (double)xi * ref->im[n];
            ci += (double)xi * ref->re[n] - (double)xr * ref->im[n];
            energy += (double)xr * xr + (double)xi * xi;
        }
        out->re[half] = cr;
        out->im[half] = ci;
        out->energy[half] = energy;
    }
}

/* What that comes to, normalised the way the search normalises it. */
static float pss_score(const struct pss_halves *seen,
                       const struct pss_reference *ref) {
    double magnitude[2];
    int half;
    for (half = 0; half < 2; half++) {
        if (seen->energy[half] <= 0.0)
            return 0.0f;
        magnitude[half] = sqrt(seen->re[half] * seen->re[half] +
                               seen->im[half] * seen->im[half]) /
                          sqrt(seen->energy[half] * ref->half_energy[half]);
    }
    return (float)(0.5 * (magnitude[0] + magnitude[1]));
}

static float pss_score_at(const float *i_samples, const float *q_samples,
                          size_t start, const struct pss_reference *ref) {
    struct pss_halves seen;
    pss_correlate(i_samples, q_samples, start, ref, &seen);
    return pss_score(&seen, ref);
}

/*
 * Every root against every place in a half-frame, added up over all the
 * half-frames the block holds.
 *
 * The primary sequence repeats every half-frame and a block has 13 of them.
 * Until 2026-12-29 the first was all that was looked at, because one is enough
 * for a cell on its own. Where cells share a channel it is not: whichever root
 * was strongest in those 5 ms was the block's answer, and at EARFCN 6200 a
 * cell that could be read in 541 of 560 blocks was found in 370
 * (.scratch/lte-operator-attribution/issues/04).
 *
 * The samples are counted by the receiver's own crystal, so a crystal in error
 * makes the sequence slide: four samples over a block at the 33 ppm of the band
 * 20 capture, where the peak is two samples wide. So the half-frames are added
 * up in PSS_GROUPS groups, near enough together for nothing to have slid far,
 * and pss_best_place() tries the groups against each other.
 *
 * `fold->sum[r][g][s]` is root r's squared scores at place s of group g.
 * Correlating directly would cost thirteen times what one half-frame did, so
 * this goes through a transform: a piece of the block at a time, each half of
 * each root as a filter, and only the places the filter covers whole are kept.
 */
#define PSS_GROUPS 5
struct pss_fold {
    float sum[LTE_N_ID_2_COUNT][PSS_GROUPS][LTE_HALF_FRAME_SAMPLES];
    size_t starts;              /* places in the whole block */
    int half_frames;            /* begun, the last of them seldom whole */
};

/* Which group a half-frame belongs to. */
static int pss_group(const struct pss_fold *fold, int half_frame) {
    return half_frame * PSS_GROUPS / fold->half_frames;
}

/* The place `half_frames` on from `first`, when it slides by `drift` samples
   in each. */
static long pss_place(long first, double drift, int half_frames) {
    return first + (long)half_frames * LTE_HALF_FRAME_SAMPLES +
           lround(drift * half_frames);
}

#define PSS_PIECE 1024
#define PSS_HALF (LTE_FFT_SIZE / 2)
#define PSS_STEP (PSS_PIECE - PSS_HALF + 1 - PSS_HALF)
static void pss_fold_block(const float *i_samples, const float *q_samples,
                           size_t pair_count,
                           const struct pss_reference *reference,
                           struct pss_fold *fold) {
    float turn_re[PSS_PIECE], turn_im[PSS_PIECE];
    float filter_re[LTE_N_ID_2_COUNT][2][PSS_PIECE];
    float filter_im[LTE_N_ID_2_COUNT][2][PSS_PIECE];
    size_t starts = pair_count - LTE_FFT_SIZE + 1, at;
    int r, half, n;

    memset(fold, 0, sizeof(*fold));
    fold->starts = starts;
    fold->half_frames = (int)((starts - 1) / LTE_HALF_FRAME_SAMPLES) + 1;

    fft_turns(PSS_PIECE, turn_re, turn_im);
    for (r = 0; r < LTE_N_ID_2_COUNT; r++) {
        for (half = 0; half < 2; half++) {
            float *re = filter_re[r][half], *im = filter_im[r][half];
            /* Scaled so that what comes back needs only the samples' energy
               taken out of it. */
            float scale = (float)(1.0 / (PSS_PIECE *
                              sqrt(reference[r].half_energy[half])));
            memset(re, 0, sizeof(filter_re[r][half]));
            memset(im, 0, sizeof(filter_im[r][half]));
            for (n = 0; n < PSS_HALF; n++) {
                re[n] = reference[r].re[half * PSS_HALF + n] * scale;
                im[n] = reference[r].im[half * PSS_HALF + n] * scale;
            }
            fft_run(re, im, PSS_PIECE, turn_re, turn_im);
        }
    }

    for (at = 0; at < starts; at += PSS_STEP) {
        float piece_re[PSS_PIECE], piece_im[PSS_PIECE];
        float energy[PSS_STEP + PSS_HALF];
        size_t have = pair_count - at < PSS_PIECE ? pair_count - at
                                                  : PSS_PIECE;
        int count = starts - at < PSS_STEP ? (int)(starts - at) : PSS_STEP;
        double sum = 0.0, all = 0.0;
        float least;

        memset(piece_re, 0, sizeof(piece_re));
        memset(piece_im, 0, sizeof(piece_im));
        memcpy(piece_re, i_samples + at, have * sizeof(*piece_re));
        memcpy(piece_im, q_samples + at, have * sizeof(*piece_im));
        /* Of the 64 samples from each place on, begun again for each piece so
           that no rounding is carried along the block. */
        for (n = 0; n < count + PSS_HALF + PSS_HALF - 1; n++) {
            sum += (double)piece_re[n] * piece_re[n] +
                   (double)piece_im[n] * piece_im[n];
            if (n >= PSS_HALF - 1) {
                int from = n - (PSS_HALF - 1);
                energy[from] = (float)sum;
                sum -= (double)piece_re[from] * piece_re[from] +
                       (double)piece_im[from] * piece_im[from];
            }
        }
        /* Silence has no score. What the running sum leaves there is rounding,
           and so is what the transform does, and one over the other is not. */
        for (n = 0; n < PSS_PIECE; n++)
            all += (double)piece_re[n] * piece_re[n] +
                   (double)piece_im[n] * piece_im[n];
        least = (float)(all * 1e-9);
        fft_run(piece_re, piece_im, PSS_PIECE, turn_re, turn_im);

        for (r = 0; r < LTE_N_ID_2_COUNT; r++) {
            float re[2][PSS_PIECE], im[2][PSS_PIECE], score[PSS_STEP];
            int place, done, run;

            for (half = 0; half < 2; half++) {
                const float *fr = filter_re[r][half], *fi = filter_im[r][half];
                /* times the conjugate, which correlates */
                for (n = 0; n < PSS_PIECE; n++) {
                    re[half][n] = piece_re[n] * fr[n] + piece_im[n] * fi[n];
                    im[half][n] = piece_im[n] * fr[n] - piece_re[n] * fi[n];
                }
                fft_run(im[half], re[half], PSS_PIECE, turn_re, turn_im);
            }
            for (n = 0; n < count; n++) {
                int o = n + PSS_HALF;
                float e0 = energy[n], e1 = energy[o];
                float a = re[0][n] * re[0][n] + im[0][n] * im[0][n];
                float b = re[1][o] * re[1][o] + im[1][o] * im[1][o];
                /* The square of half the sum of the two halves' magnitudes,
                   each against the energy it was taken over. */
                score[n] = e0 > least && e1 > least
                               ? 0.25f * (a / e0 + b / e1 +
                                          2.0f * sqrtf(a / e0 * (b / e1)))
                               : 0.0f;
            }
            place = (int)(at % LTE_HALF_FRAME_SAMPLES);
            half = (int)(at / LTE_HALF_FRAME_SAMPLES);
            for (done = 0; done < count; done += run, half++) {
                float *sum = fold->sum[r][pss_group(fold, half)];
                run = LTE_HALF_FRAME_SAMPLES - place;
                if (run > count - done)
                    run = count - done;
                for (n = 0; n < run; n++)
                    sum[place + n] += score[done + n];
                place = 0;
            }
        }
    }
}

/*
 * Where one root adds up to most, and how fast it slides.
 *
 * The slides tried reach as far as the whole-subcarrier sweep does, 94 parts
 * per million, in steps that leave half a sample over a block. Returns the mean
 * squared score there.
 */
#define PSS_DRIFT_STEP 0.15
#define PSS_DRIFT_STEPS 6
static float pss_best_place(const struct pss_fold *fold, int n_id_2,
                            size_t *place, double *drift) {
    int places = fold->starts < LTE_HALF_FRAME_SAMPLES
                     ? (int)fold->starts : LTE_HALF_FRAME_SAMPLES;
    float best = 0.0f;
    int step, g, n;

    *place = 0;
    *drift = 0.0;
    /* Outward from none, which wins where nothing tells them apart. */
    for (step = 0; step <= 2 * PSS_DRIFT_STEPS; step++) {
        double slide = PSS_DRIFT_STEP * (step % 2 ? -(step + 1) / 2 : step / 2);
        float total[LTE_HALF_FRAME_SAMPLES];

        memset(total, 0, sizeof(total));
        for (g = 0; g < PSS_GROUPS; g++) {
            const float *sum = fold->sum[n_id_2][g];
            double middle = ((g + 0.5) * fold->half_frames / PSS_GROUPS) - 0.5;
            int by = (int)lround(slide * middle);
            /* A place that slides over the end belongs to the half-frame
               beside, which the group holds as well. */
            for (n = 0; n < places; n++) {
                int at = n + by;
                if (at < 0)
                    at += LTE_HALF_FRAME_SAMPLES;
                else if (at >= LTE_HALF_FRAME_SAMPLES)
                    at -= LTE_HALF_FRAME_SAMPLES;
                total[n] += sum[at];
            }
        }
        for (n = 0; n < places; n++) {
            float mean = total[n] /
                (float)(1 + (fold->starts - 1 - (size_t)n) /
                                LTE_HALF_FRAME_SAMPLES);
            if (mean > best) {
                best = mean;
                *place = (size_t)n;
                *drift = slide;
            }
        }
    }
    return best;
}

/* One root at one place, over every half-frame: its strongest score, and the
   tuning error from the phase between the two halves of the symbol. The phase
   is 64 samples of that error and half a turn is half a subcarrier, so this
   reads +-7.5 kHz and no further. */
static float pss_read_place(const float *i_samples, const float *q_samples,
                            size_t pair_count, double sample_rate,
                            const struct pss_reference *root, size_t first,
                            double drift, double *offset_hz) {
    double turn_re = 0.0, turn_im = 0.0;
    float strongest = 0.0f;
    size_t at;
    int k;

    for (k = 0; (at = (size_t)pss_place((long)first, drift, k)) +
                    LTE_FFT_SIZE <= pair_count; k++) {
        struct pss_halves seen;
        double energy;
        float score;

        pss_correlate(i_samples, q_samples, at, root, &seen);
        score = pss_score(&seen, root);
        energy = seen.energy[0] + seen.energy[1];
        if (score > strongest)
            strongest = score;
        if (energy > 0.0) {
            turn_re += (seen.re[1] * seen.re[0] + seen.im[1] * seen.im[0]) /
                       energy;
            turn_im += (seen.im[1] * seen.re[0] - seen.re[1] * seen.im[0]) /
                       energy;
        }
    }
    *offset_hz = atan2(turn_im, turn_re) * sample_rate /
                 (2.0 * M_PI * (double)PSS_HALF);
    return strongest;
}

/* A second, tiny pass either side of a place, for anyone drawing it. */
static void pss_profile(const float *i_samples, const float *q_samples,
                        size_t pair_count, int n_id_2, long at,
                        struct lte_trace *trace) {
    struct pss_reference root;
    int n;

    pss_reference_build(n_id_2, &root);
    for (n = 0; n < LTE_TRACE_PROFILE; n++) {
        long here = at - LTE_TRACE_PROFILE / 2 + n;
        trace->profile[n] =
            here < 0 || (size_t)here + LTE_FFT_SIZE > pair_count
                ? 0.0f
                : pss_score_at(i_samples, q_samples, (size_t)here, &root);
    }
    trace->profile_count = LTE_TRACE_PROFILE;
    trace->profile_peak = LTE_TRACE_PROFILE / 2;
}

/* `per_root`, when it is given, is each root at its own best place, in the
   order of the roots. `result` is the one that adds up to most. */
static int pss_detect_scan(const float *i_samples, const float *q_samples,
                           size_t pair_count, double sample_rate,
                           struct lte_pss_result *result,
                           struct lte_pss_result *per_root) {
    struct pss_reference reference[LTE_N_ID_2_COUNT];
    struct lte_pss_result root[LTE_N_ID_2_COUNT];
    struct pss_fold fold;
    float best = 0.0f;
    int best_root = -1, r, o;

    if (!result)
        return -1;
    memset(result, 0, sizeof(*result));
    if (per_root)
        memset(per_root, 0, LTE_N_ID_2_COUNT * sizeof(*per_root));
    if (!i_samples || !q_samples || pair_count < LTE_FFT_SIZE)
        return -1;
    /* The whole file's arithmetic is LTE's grid; a stream on another one is
       refused rather than quietly resampled. */
    if (fabs(sample_rate - LTE_SAMPLE_RATE_HZ) > 1.0)
        return -1;

    for (r = 0; r < LTE_N_ID_2_COUNT; r++)
        pss_reference_build(r, &reference[r]);
    pss_fold_block(i_samples, q_samples, pair_count, reference, &fold);

    /* Each root's own best place, not only the winner's. Two cells on one
       carrier commonly differ in N_ID_2 -- EARFCN 3625 here carries PCI 190
       and PCI 402, roots 1 and 0 -- and keeping only where the best root
       peaked is what made the second one invisible. */
    memset(root, 0, sizeof(root));
    for (r = 0; r < LTE_N_ID_2_COUNT; r++) {
        float most = pss_best_place(&fold, r, &root[r].useful_start,
                                    &root[r].drift);
        if (most <= 0.0f)
            continue;
        root[r].n_id_2 = r;
        root[r].peak = pss_read_place(i_samples, q_samples, pair_count,
                                      sample_rate, &reference[r],
                                      root[r].useful_start, root[r].drift,
                                      &root[r].frequency_offset_hz);
        root[r].detected = root[r].peak >= LTE_PSS_MIN_CORRELATION;
        if (most > best) {
            best = most;
            best_root = r;
        }
    }
    if (best_root < 0)
        return 0;

    /* What the other two roots managed at their own best place. A cell on its
       own beats them by a wide margin; noise does not. */
    for (r = 0; r < LTE_N_ID_2_COUNT; r++)
        for (o = 0; o < LTE_N_ID_2_COUNT; o++)
            if (o != r && root[o].peak > root[r].runner_up)
                root[r].runner_up = root[o].peak;
    *result = root[best_root];
    if (per_root)
        memcpy(per_root, root, sizeof(root));
    return result->detected;
}

int lte_pss_detect(const float *i_samples, const float *q_samples,
                   size_t pair_count, double sample_rate,
                   struct lte_pss_result *result, struct lte_trace *trace) {
    int found = pss_detect_scan(i_samples, q_samples, pair_count, sample_rate,
                                result, NULL);
    if (trace && found > 0)
        pss_profile(i_samples, q_samples, pair_count, result->n_id_2,
                    (long)result->useful_start, trace);
    return found;
}


/* ------------------------------------------------------------------ */
/* SSS, and the cell the two of them describe.                        */
/* ------------------------------------------------------------------ */

/*
 * How many half-frames of the secondary sequence to add up. A sample block
 * covers 13 or 14. The two halves of a frame carry different sequences, and
 * each identity says what both of them are.
 */
#define LTE_SSS_MAX_HALVES 16
#define LTE_SSS_PAIRS (LTE_SYNC_SUBCARRIERS - 1)

/* One half-frame's differential reading of the secondary-sequence symbol. */
struct sss_observation {
    float re[LTE_SSS_PAIRS];
    float im[LTE_SSS_PAIRS];
};

/*
 * Read the symbol differentially: each subcarrier times the conjugate of its
 * neighbour.
 *
 * The channel cancels because two neighbouring subcarriers went through
 * almost the same one, and so does any error in where the symbol's window was
 * placed -- a timing error is a phase ramp across the subcarriers, and
 * neighbouring points on a ramp differ by a constant that the whole
 * correlation absorbs. That is the property this file needs and the reason
 * the obvious alternative was abandoned: dividing the secondary sequence by a
 * channel measured from the primary one works on a signal built to be perfect
 * and fails on live air, where the two symbols are not sampled at quite the
 * same point of their own symbols. Live captures that scored 0.44 that way --
 * indistinguishable from noise -- score 0.75 this way.
 *
 * The cost is that a sequence and its negation read alike. No two candidates
 * are negations of each other, so nothing is lost.
 */
static void sss_differential(const float *re, const float *im, int integer,
                             struct sss_observation *observation) {
    int n;
    for (n = 0; n < LTE_SSS_PAIRS; n++) {
        /* A tuning error of whole subcarriers moves every one of them along
           by that many and does nothing else. */
        int here = (sync_subcarrier(n) + integer) & (LTE_FFT_SIZE - 1);
        int next = (sync_subcarrier(n + 1) + integer) & (LTE_FFT_SIZE - 1);
        observation->re[n] = re[here] * re[next] + im[here] * im[next];
        observation->im[n] = im[here] * re[next] - re[here] * im[next];
    }
}

static void sss_observe(const float *i_samples, const float *q_samples,
                        size_t start, double offset_hz, double sample_rate,
                        struct sss_observation *observation) {
    float re[LTE_FFT_SIZE], im[LTE_FFT_SIZE];

    symbol_fft_corrected(i_samples, q_samples, start, start, offset_hz,
                         sample_rate, re, im);
    sss_differential(re, im, 0, observation);
}

/* The 62 elements a candidate identity and half-frame would have. */
static void sss_candidate(int n_id_1, int n_id_2, int subframe5,
                          const int *s, const int *c, const int *z,
                          int *values) {
    int m0, m1, n;
    sss_shifts(n_id_1, &m0, &m1);
    for (n = 0; n < 31; n++) {
        int s0 = s[(n + m0) % 31];
        int s1 = s[(n + m1) % 31];
        int c0 = c[(n + n_id_2) % 31];
        int c1 = c[(n + n_id_2 + 3) % 31];
        if (!subframe5) {
            values[2 * n] = s0 * c0;
            values[2 * n + 1] = s1 * c1 * z[(n + (m0 % 8)) % 31];
        } else {
            values[2 * n] = s1 * c0;
            values[2 * n + 1] = s0 * c1 * z[(n + (m1 % 8)) % 31];
        }
    }
}

/* What every identity's differential reading would be, in each half-frame. */
struct sss_weights {
    float of[2][LTE_N_ID_1_COUNT][LTE_SSS_PAIRS];
};

/* How much of one reading one identity accounts for. Four sums side by side:
   the additions of a single one may not be reordered, so no compiler would do
   more than one at a time. */
static float sss_match(const struct sss_observation *seen,
                       const float *weight) {
    float re[4] = { 0.0f, 0.0f, 0.0f, 0.0f }, im[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    float sum_re, sum_im;
    int n, k;

    for (n = 0; n + 4 <= LTE_SSS_PAIRS; n += 4) {
        for (k = 0; k < 4; k++)
            re[k] += seen->re[n + k] * weight[n + k];
        for (k = 0; k < 4; k++)
            im[k] += seen->im[n + k] * weight[n + k];
    }
    sum_re = re[0] + re[1] + re[2] + re[3];
    sum_im = im[0] + im[1] + im[2] + im[3];
    for (; n < LTE_SSS_PAIRS; n++) {
        sum_re += seen->re[n] * weight[n];
        sum_im += seen->im[n] * weight[n];
    }
    return sqrtf(sum_re * sum_re + sum_im * sum_im);
}

static void sss_weights_build(int n_id_2, struct sss_weights *weights) {
    int s[31], c[31], z[31];
    int half, id, n;

    sss_base_sequences(s, c, z);
    for (half = 0; half < 2; half++) {
        for (id = 0; id < LTE_N_ID_1_COUNT; id++) {
            int values[LTE_SYNC_SUBCARRIERS];
            sss_candidate(id, n_id_2, half, s, c, z, values);
            for (n = 0; n < LTE_SSS_PAIRS; n++)
                weights->of[half][id][n] = (float)(values[n] * values[n + 1]);
        }
    }
}

/* The secondary-sequence symbol of every half-frame a block holds. */
struct sss_symbols {
    float re[LTE_SSS_MAX_HALVES][LTE_FFT_SIZE];
    float im[LTE_SSS_MAX_HALVES][LTE_FFT_SIZE];
    int count;
};

/* Take them where one cyclic prefix puts them -- 23 samples from where the
   other does, far enough that the wrong one lands outside the symbol
   altogether, which is the only measurement in the chain that tells the two
   apart. `offset_hz` is the part of the tuning error less than a subcarrier. */
static void sss_read_symbols(const float *i_samples, const float *q_samples,
                             size_t pair_count,
                             const struct lte_pss_result *pss, int lead,
                             double offset_hz, double sample_rate,
                             struct sss_symbols *symbols) {
    long first = (long)pss->useful_start - lead;
    size_t start;

    symbols->count = 0;
    if (first < 0)
        return;
    while (symbols->count < LTE_SSS_MAX_HALVES &&
           (start = (size_t)pss_place(first, pss->drift, symbols->count)) +
                   LTE_FFT_SIZE <= pair_count) {
        symbol_fft_corrected(i_samples, q_samples, start, start, offset_hz,
                             sample_rate, symbols->re[symbols->count],
                             symbols->im[symbols->count]);
        symbols->count++;
    }
}

/* One identity as the secondary sequence reads it: which, in which half of its
   frame the block's first one is, and what it and the next best came to. */
struct sss_pick {
    int n_id_1;
    int subframe5;
    float score;
    float runner_up;
    int stands_clear;           /* of what it has to beat; the caller's */
};

/* Take one identity's part out of a differential reading. */
static void sss_remove(struct sss_observation *seen, const float *theirs) {
    float re = 0.0f, im = 0.0f;
    int n;

    for (n = 0; n < LTE_SSS_PAIRS; n++) {
        re += seen->re[n] * theirs[n] / LTE_SSS_PAIRS;
        im += seen->im[n] * theirs[n] / LTE_SSS_PAIRS;
    }
    for (n = 0; n < LTE_SSS_PAIRS; n++) {
        seen->re[n] -= re * theirs[n];
        seen->im[n] -= im * theirs[n];
    }
}

/*
 * How well those symbols match each identity, moved by `integer` subcarriers.
 *
 * Every N_ID_1 is scored twice, for the first half-frame here being the first
 * or the second of its frame, and the others follow in turn. They are added by
 * magnitude rather than coherently: milliseconds apart the channel and whatever
 * frequency error is left have turned the symbol by an unknown amount, and
 * adding those directly would cancel as often as it reinforced.
 *
 * With `count` of them in `without`, it is the best once their parts have been
 * taken out. The runner-up is not always what an identity has to beat. Two
 * cells can send the same primary sequence at the same instant, which is one
 * peak with two secondary sequences under it, and then each is the other's
 * runner-up. And a cell with next to no noise on it comes to 0.95 where its own
 * runner-up, a sequence much like it, comes to 0.75. The differential reading
 * of several cells is about the sum of theirs, so one can be measured and
 * removed. Those removed are never the answer: a channel that is not flat
 * leaves some of each.
 */
static int sss_try(const struct sss_symbols *symbols, int integer,
                   const struct sss_weights *weights,
                   const struct sss_pick *without, int count,
                   struct sss_pick *out, float *scores) {
    float total[2][LTE_N_ID_1_COUNT];
    double magnitude = 0.0;
    int half, first, id, k, n;

    memset(out, 0, sizeof(*out));
    memset(total, 0, sizeof(total));
    for (half = 0; half < symbols->count; half++) {
        struct sss_observation seen;
        sss_differential(symbols->re[half], symbols->im[half], integer, &seen);
        for (n = 0; n < LTE_SSS_PAIRS; n++)
            magnitude += sqrt((double)seen.re[n] * seen.re[n] +
                              (double)seen.im[n] * seen.im[n]);
        for (k = 0; k < count; k++)
            sss_remove(&seen, weights->of[without[k].subframe5 ^ (half & 1)]
                                         [without[k].n_id_1]);
        for (first = 0; first < 2; first++)
            for (id = 0; id < LTE_N_ID_1_COUNT; id++)
                total[first][id] +=
                    sss_match(&seen, weights->of[first ^ (half & 1)][id]);
    }
    if (magnitude <= 0.0)
        return -1;

    for (id = 0; id < LTE_N_ID_1_COUNT; id++) {
        for (k = 0; k < count && id != without[k].n_id_1; k++)
            ;
        if (k < count)
            continue;
        for (first = 0; first < 2; first++) {
            float reached = (float)(total[first][id] / magnitude);
            /* The chart wants one line, not two interleaved, so it gets the
               better of the two at each identity. */
            if (scores && (first == 0 || reached > scores[id]))
                scores[id] = reached;
            if (reached > out->score) {
                out->runner_up = out->score;
                out->score = reached;
                out->n_id_1 = id;
                out->subframe5 = first;
            } else if (reached > out->runner_up) {
                out->runner_up = reached;
            }
        }
    }
    return 0;
}

/* One root's symbol with a known tuning error put on it. */
static void pss_reference_at(int n_id_2, double offset_hz, double sample_rate,
                             struct pss_reference *reference) {
    double step = 2.0 * M_PI * offset_hz / sample_rate;
    int n;

    pss_reference_build(n_id_2, reference);
    for (n = 0; n < LTE_FFT_SIZE; n++) {
        float c = (float)cos(step * n), s = (float)sin(step * n);
        float re = reference->re[n], im = reference->im[n];
        reference->re[n] = re * c - im * s;
        reference->im[n] = re * s + im * c;
    }
}

/* Mean squared correlation over every half-frame there is, the first symbol
   beginning at `first`. */
static float pss_mean_at(const float *i_samples, const float *q_samples,
                         size_t pair_count, const struct pss_reference *root,
                         long first, double drift) {
    double energy = root->half_energy[0] + root->half_energy[1], sum = 0.0;
    int seen, n;
    long at;

    for (seen = 0; (size_t)(at = pss_place(first, drift, seen)) +
                       LTE_FFT_SIZE <= pair_count; seen++) {
        float cr = 0.0f, ci = 0.0f, power = 0.0f;
        for (n = 0; n < LTE_FFT_SIZE; n++) {
            float xr = i_samples[at + n], xi = q_samples[at + n];
            cr += xr * root->re[n] + xi * root->im[n];
            ci += xi * root->re[n] - xr * root->im[n];
            power += xr * xr + xi * xi;
        }
        if (power > 0.0f)
            sum += ((double)cr * cr + (double)ci * ci) / (power * energy);
    }
    return seen ? (float)(sum / seen) : 0.0f;
}

/*
 * Find the primary sequence's peak again, now that the whole tuning error is
 * known.
 *
 * The first search had to run without it, and a frequency offset does not
 * merely weaken a Zadoff-Chu correlation -- it moves it. The sequence is a
 * chirp, so an error in frequency and an error in time trade against each
 * other, and the peak lands somewhere other than the symbol boundary. On the
 * band 20 captures here the displacement is about seven samples, which is
 * inside the cyclic prefix and so does no harm to the secondary sequence, and
 * a great deal of harm to everything after it: seven samples is a phase ramp
 * of a third of a turn per subcarrier across the broadcast channel, which
 * the channel estimate cannot follow.
 *
 * With the offset removed the correlation can also be taken whole rather than
 * in two halves, which is what the halves were only ever a workaround for.
 * Every half-frame counts here too, and `*peak` is then the score of the
 * strongest one at the place they settle on.
 */
static size_t pss_refine_timing(const float *i_samples, const float *q_samples,
                                size_t pair_count, double sample_rate,
                                double offset_hz, int n_id_2, size_t around,
                                double drift, float *peak, float *sidelobe) {
    struct pss_reference root;
    float score[2 * LTE_TIMING_SEARCH + 1];
    long from = (long)around - LTE_TIMING_SEARCH, at, settled = (long)around;
    double settled_drift = drift;
    float most = 0.0f;
    int count = 0, best = 0, n, k;

    if (from < 0)
        from = 0;
    pss_reference_at(n_id_2, offset_hz, sample_rate, &root);
    for (at = from; at <= (long)around + LTE_TIMING_SEARCH &&
                    (size_t)at + LTE_FFT_SIZE <= pair_count; at++) {
        score[count] = sqrtf(pss_mean_at(i_samples, q_samples, pair_count,
                                         &root, at, drift));
        if (score[count] > score[best])
            best = count;
        count++;
    }

    /* The slide was found from groups of half-frames, which leaves the first
       place a sample out. Settle the two together, one half-frame at a time. */
    at = from + best;
    for (n = -1; n <= 1; n++) {
        double slide = drift + n * PSS_DRIFT_STEP;
        for (k = -2; k <= 2; k++) {
            float mean;
            if (at + k < 0 || (size_t)(at + k) + LTE_FFT_SIZE > pair_count)
                continue;
            mean = pss_mean_at(i_samples, q_samples, pair_count, &root,
                               at + k, slide);
            if (mean > most) {
                most = mean;
                settled = at + k;
                settled_drift = slide;
            }
        }
    }

    *sidelobe = 0.0f;
    for (n = 0; n < count; n++)
        if ((n - best <= -LTE_TIMING_GUARD || n - best >= LTE_TIMING_GUARD) &&
            score[n] > *sidelobe)
            *sidelobe = score[n];
    *peak = 0.0f;
    for (k = 0; (size_t)(at = pss_place(settled, settled_drift, k)) +
                    LTE_FFT_SIZE <= pair_count; k++) {
        float one = pss_score_at(i_samples, q_samples, (size_t)at, &root);
        if (one > *peak)
            *peak = one;
    }
    return (size_t)settled;
}

/* Defined with the broadcast channel below, because it reads the same
   reference signals. */
static double refine_offset(const float *i_samples, const float *q_samples,
                            double sample_rate, int pci,
                            size_t subframe0_start, double coarse);

/*
 * The cell one identity makes: where its frame begins, its own frequency
 * offset, and which cyclic prefix. 0 when these samples do not hold its
 * subframe 0, or when its reference signals were needed and are not there.
 */
static int cell_from_pick(const float *i_samples, const float *q_samples,
                          size_t pair_count, double sample_rate,
                          const struct lte_pss_result *pss,
                          const struct sss_pick *pick, double offset,
                          int extended_cp, int little_noise,
                          struct lte_cell *out) {
    struct lte_cell cell;
    float coherence[LTE_PORT_COUNT];
    /*
     * The PSS found sits at a known offset into its subframe, and SSS has just
     * said which subframe that was; a PSS from subframe 5 puts subframe 0 five
     * subframes earlier, which may be before these samples started, in which
     * case the next frame's is the one to report.
     */
    long start = (long)pss->useful_start - LTE_PSS_USEFUL_OFFSET -
                 (pick->subframe5 ? LTE_HALF_FRAME_SAMPLES : 0);

    while (start < 0)
        start += LTE_FRAME_SAMPLES;
    if ((size_t)start + LTE_SUBFRAME_SAMPLES > pair_count)
        return 0;

    memset(&cell, 0, sizeof(cell));
    cell.detected = 1;
    cell.n_id_1 = pick->n_id_1;
    cell.n_id_2 = pss->n_id_2;
    cell.pci = 3 * pick->n_id_1 + pss->n_id_2;
    cell.half_frame = pick->subframe5;
    cell.subframe0_start = (size_t)start;
    cell.pss_correlation = pss->peak;
    cell.pss_runner_up = pss->runner_up;
    cell.sss_correlation = pick->score;
    cell.sss_runner_up = pick->runner_up;
    /* `offset` is the whole-subcarrier part the primary sequence could not see,
       plus the fraction it could. Only together are they the tuning error, and
       the reference signals say it more finely. */
    cell.frequency_offset_hz =
        refine_offset(i_samples, q_samples, sample_rate, cell.pci,
                      cell.subframe0_start, offset);
    /*
     * One that is only clear of what is left without both may still be a cell:
     * two level ones with little noise on them spoil each other's margin even
     * with one removed. The reference signals are keyed on the whole identity,
     * and one that is not there does not read them. They are also only where
     * the normal prefix puts them, and with two cells on the peak the extended
     * one can score a little more.
     */
    if ((!pick->stands_clear || extended_cp) &&
        !(little_noise &&
          lte_port_coherence(i_samples, q_samples, pair_count, sample_rate,
                             &cell, coherence) &&
          coherence[0] >= LTE_PORT_COHERENCE_PRESENT)) {
        if (!pick->stands_clear)
            return 0;
        cell.extended_cp = 1;
        cell.frequency_offset_hz = offset;
    }
    *out = cell;
    return 1;
}

/*
 * Everything after the primary sequence, given one: the whole-subcarrier
 * sweep, both cyclic prefixes, the secondary sequence, the refined timing and
 * the frame boundary.
 *
 * Split out so it can be run over a root the block's *best* correlation did
 * not win. A carrier holding two cells presents two peaks, and reading only
 * the stronger one is why EARFCN 3625 looked like a single cell alternating
 * between two identities.
 *
 * `pss` is taken by value: the timing refinement moves the peak, and that
 * belongs to this attempt rather than to the caller's copy.
 *
 * `cells` gets what is a cell of the strongest identity and the one beside it,
 * from the front. Returns 1 when either is.
 */
static int cell_from_pss(const float *i_samples, const float *q_samples,
                         size_t pair_count, double sample_rate,
                         struct lte_pss_result pss,
                         struct lte_cell cells[LTE_CELLS_PER_ROOT],
                         struct lte_trace *trace) {
    struct lte_cell *cell = cells;
    /* The strongest identity, the one beside it, and what is left without
       either. */
    struct sss_pick picks[LTE_CELLS_PER_ROOT], *best = &picks[0], rest;
    float min_ratio;
    int found = 0;
    struct sss_weights weights;
    struct sss_symbols symbols[2];
    float scores[2][LTE_N_ID_1_COUNT];
    float winning_scores[LTE_N_ID_1_COUNT];
    int leads[2] = { LTE_SSS_LEAD_NORMAL, LTE_SSS_LEAD_EXTENDED };
    int best_index = -1, best_integer = 0;
    /* What each cyclic-prefix hypothesis reached, kept apart from the winner
       so a verdict of "normal" can be read beside the number that beat. */
    float cp_best[2] = { 0.0f, 0.0f };
    int cp_seen[2] = { 0, 0 }, shift;
    float sidelobe = 0.0f;
    /* As the first search scored it, before the offset was taken out. */
    const int little_noise = pss.peak >= LTE_PSS_LITTLE_NOISE;
    double offset;
    int k, integer;

    memset(cells, 0, LTE_CELLS_PER_ROOT * sizeof(*cells));
    memset(picks, 0, sizeof(picks));
    if (trace) {
        /* Everything but the profile, which the primary search has already
           drawn for this cell. Clearing that too left the chart of it empty
           on every cell ever found. */
        trace->valid = 0;
        trace->candidate_count = 0;
        trace->channel_count = 0;
        trace->element_count = 0;
        memset(scores, 0, sizeof(scores));
    }
    if (!pss.detected)
        return 0;
    /* A block that begins between the two symbols has the secondary one of
       every half-frame but its first. */
    if (pss.useful_start < LTE_SSS_LEAD_EXTENDED &&
        pss.useful_start + LTE_HALF_FRAME_SAMPLES + LTE_FFT_SIZE <= pair_count)
        pss.useful_start =
            (size_t)pss_place((long)pss.useful_start, pss.drift, 1);
    sss_weights_build(pss.n_id_2, &weights);
    for (k = 0; k < 2; k++)
        sss_read_symbols(i_samples, q_samples, pair_count, &pss, leads[k],
                         pss.frequency_offset_hz, sample_rate,
                         &symbols[k]);

    /*
     * Both cyclic prefixes, and every whole-subcarrier tuning error the
     * primary sequence could not report.
     *
     * The integer sweep is not an optimisation, it is the other half of the
     * frequency measurement. Two subcarriers of error leaves the primary
     * correlation standing -- degraded, but well over the floor -- while
     * putting every subcarrier the secondary sequence needs two places from
     * where it is read, so the search confidently returns a wrong identity or
     * none. On the captures here the answer is two, and finding it turns an
     * agreement of 36 of 61 into 52.
     */
    for (k = 0; k < 2 && best->score < LTE_SSS_CONFIDENT; k++) {
        int step;
        /* Outward from zero -- 0, -1, +1, -2, +2 -- so the common answer is
           reached in a few hypotheses rather than after all eleven. */
        for (step = 0; step <= 2 * LTE_INTEGER_OFFSETS; step++) {
            struct sss_pick here;
            integer = (step + 1) / 2;
            if (step % 2)
                integer = -integer;
            if (best->score >= LTE_SSS_CONFIDENT &&
                best->score >= sss_min_ratio(symbols[k].count) *
                                   best->runner_up)
                break;
            if (sss_try(&symbols[k], integer, &weights, NULL, 0, &here,
                        trace ? scores[k] : NULL) < 0)
                continue;
            if (!cp_seen[k] || here.score > cp_best[k]) {
                cp_best[k] = here.score;
                cp_seen[k] = 1;
            }
            if (best_index < 0 || here.score > best->score) {
                *best = here;
                best_index = k;
                best_integer = integer;
                if (trace)
                    memcpy(winning_scores, scores[k], sizeof(winning_scores));
            }
        }
    }
    /* Whatever happens next, say what was measured. A refusal that reports
       nothing cannot be told from a band with no cell in it. */
    cell->pss_correlation = pss.peak;
    cell->pss_runner_up = pss.runner_up;
    cell->sss_correlation = best->score;
    cell->sss_runner_up = best->runner_up;
    cell->frequency_offset_hz = pss.frequency_offset_hz;
    if (best_index < 0)
        return 0;
    sss_try(&symbols[best_index], best_integer, &weights, picks, 1, &picks[1],
            NULL);
    sss_try(&symbols[best_index], best_integer, &weights, picks, 2, &rest,
            NULL);
    min_ratio = sss_min_ratio(symbols[best_index].count);
    picks[1].stands_clear =
        picks[1].score > 0.0f &&
        picks[1].score >= min_ratio * picks[1].runner_up;
    /* Beside a cell that stands clear, one that scored more is a cell too. */
    best->stands_clear = picks[1].stands_clear ||
                         best->score >= min_ratio * best->runner_up;

    /*
     * The tuning error is known now, so the primary sequence's peak can be
     * found properly -- see pss_refine_timing. Everything below is measured
     * from it, so this has to happen before the frame boundary is worked out.
     */
    offset = pss.frequency_offset_hz +
             (double)best_integer * LTE_SUBCARRIER_SPACING_HZ;

    /*
     * The hypothesis the search never reached, measured now that it cannot
     * change anything.
     *
     * The loop above stops at the first prefix that clears LTE_SSS_CONFIDENT,
     * so on a strong cell the other one is not merely beaten, it is unasked --
     * and "normal CP" was printed as though a comparison had happened. Doing
     * it here rather than inside the loop is deliberate: the decision keeps
     * exactly the early exit it had, and this cannot promote a hypothesis the
     * search declined to try.
     *
     * Unconditional, and cheap for the same reason the early exit is not: what
     * that exit avoids is up to eleven integer hypotheses times two prefixes,
     * and this is one secondary-sequence read at an offset already known.
     */
    {
        int other = best_index == 0 ? 1 : 0;
        if (!cp_seen[other]) {
            struct sss_pick here;
            if (sss_try(&symbols[other], best_integer, &weights, NULL, 0,
                        &here, NULL) == 0) {
                cp_best[other] = here.score;
                cp_seen[other] = 1;
            }
        }
    }

    {
        float refined_peak = 0.0f;
        size_t refined = pss_refine_timing(i_samples, q_samples, pair_count,
                                           sample_rate, offset, pss.n_id_2,
                                           pss.useful_start, pss.drift,
                                           &refined_peak,
                                           &sidelobe);
        shift = (int)((long)refined - (long)pss.useful_start);
        pss.useful_start = refined;
        pss.peak = refined_peak;
    }

    for (k = 0; k < LTE_CELLS_PER_ROOT; k++) {
        struct lte_cell *next = &cells[found];

        /* Not clear of its runner-up, nor both clear of what is left without
           either and under a primary sequence with little noise on it. */
        if (!picks[k].stands_clear &&
            (!little_noise || picks[k].score < min_ratio * rest.score))
            continue;
        if (!cell_from_pick(i_samples, q_samples, pair_count, sample_rate,
                            &pss, &picks[k], offset, best_index == 1,
                            little_noise, next))
            continue;
        next->integer_offset = best_integer;
        next->timing_sidelobe = sidelobe;
        next->timing_shift = shift;
        memcpy(next->cp_score, cp_best, sizeof(next->cp_score));
        memcpy(next->cp_measured, cp_seen, sizeof(next->cp_measured));
        found++;
    }
    if (!found)
        return 0;
    if (trace) {
        memcpy(trace->candidate, winning_scores, sizeof(trace->candidate));
        trace->candidate_count = LTE_N_ID_1_COUNT;
        trace->candidate_best = best->n_id_1;
        trace->valid = 1;
    }
    return 1;
}

/*
 * The cells each root leads to, LTE_CELLS_PER_ROOT for each in turn, and which
 * of them the block is about: -1 when there is none, and then cells[0] is what
 * the strongest root measured to.
 *
 * It is the one whose two sequences are strongest together. The strongest
 * primary one alone, which is what decided until 2026-12-29, is often a
 * neighbour's or nobody's: over 679 blocks it chose a cell that could be read
 * in 607, and the two together in 648. The secondary one alone was right in
 * 614, because a strong cell's makes a fair match under another root as well.
 * The ticket has the counts (.scratch/lte-operator-attribution/issues/04).
 */
static int search_roots(const float *i_samples, const float *q_samples,
                        size_t pair_count, double sample_rate,
                        struct lte_cell cells[LTE_MAX_CELLS_PER_CARRIER],
                        struct lte_trace *trace) {
    struct lte_pss_result best, per_root[LTE_N_ID_2_COUNT];
    struct lte_cell drawn[LTE_CELLS_PER_ROOT];
    float most = 0.0f;
    int chosen = -1, r;

    memset(cells, 0, LTE_MAX_CELLS_PER_CARRIER * sizeof(*cells));
    /* Each root has to pass on its own. The one that adds up to most may have
       no half-frame that does. */
    if (pss_detect_scan(i_samples, q_samples, pair_count, sample_rate, &best,
                        per_root) < 0 ||
        (!per_root[0].detected && !per_root[1].detected &&
         !per_root[2].detected))
        return -1;
    for (r = 0; r < LTE_N_ID_2_COUNT; r++) {
        int first = r * LTE_CELLS_PER_ROOT;
        float together;
        if (cell_from_pss(i_samples, q_samples, pair_count, sample_rate,
                          per_root[r], &cells[first], NULL) != 1)
            continue;
        together = lte_cell_strength(&cells[first]);
        if (together > most) {
            most = together;
            chosen = first;
        }
    }
    r = chosen < 0 ? best.n_id_2 : chosen / LTE_CELLS_PER_ROOT;
    while (!per_root[r].detected)
        r = (r + 1) % LTE_N_ID_2_COUNT;
    if (trace) {
        pss_profile(i_samples, q_samples, pair_count, r,
                    (long)per_root[r].useful_start, trace);
        cell_from_pss(i_samples, q_samples, pair_count, sample_rate,
                      per_root[r], drawn, trace);
    }
    /* What the strongest root came to is worth having where nothing passed. */
    if (chosen < 0)
        cells[0] = cells[r * LTE_CELLS_PER_ROOT];
    return chosen;
}

int lte_cell_search(const float *i_samples, const float *q_samples,
                    size_t pair_count, double sample_rate,
                    struct lte_cell *cell, struct lte_trace *trace) {
    struct lte_cell cells[LTE_MAX_CELLS_PER_CARRIER];
    int chosen;

    if (!cell)
        return -1;
    chosen = search_roots(i_samples, q_samples, pair_count, sample_rate, cells,
                          trace);
    *cell = cells[chosen < 0 ? 0 : chosen];
    return chosen >= 0;
}

/* Every N_ID_1 against one half of the frame, over all the frames there are.
   Added by magnitude, for the reason sss_try gives. */
struct sss_fold {
    double score[LTE_N_ID_1_COUNT];
    double magnitude;
};

static void sss_fold_half(const float *i_samples, const float *q_samples,
                          size_t pair_count, double sample_rate,
                          double offset_hz, const struct sss_weights *weights,
                          int half, long at, struct sss_fold *fold) {
    int id, n;

    memset(fold, 0, sizeof(*fold));
    for (; (size_t)at + LTE_FFT_SIZE <= pair_count; at += LTE_FRAME_SAMPLES) {
        struct sss_observation seen;
        sss_observe(i_samples, q_samples, (size_t)at, offset_hz, sample_rate,
                    &seen);
        for (n = 0; n < LTE_SSS_PAIRS; n++)
            fold->magnitude += sqrt((double)seen.re[n] * seen.re[n] +
                                    (double)seen.im[n] * seen.im[n]);
        for (id = 0; id < LTE_N_ID_1_COUNT; id++)
            fold->score[id] += sss_match(&seen, weights->of[half][id]);
    }
}

/* What the search leaves for the charts, of a cell it did not find. */
static void measured_trace(const float *i_samples, const float *q_samples,
                           size_t pair_count, int n_id_2, long pss_at,
                           const struct sss_fold *fold, int n_id_1,
                           struct lte_trace *trace) {
    int n;

    memset(trace, 0, sizeof(*trace));
    pss_profile(i_samples, q_samples, pair_count, n_id_2, pss_at, trace);
    for (n = 0; n < LTE_N_ID_1_COUNT; n++)
        trace->candidate[n] = (float)(fold->score[n] / fold->magnitude);
    trace->candidate_count = LTE_N_ID_1_COUNT;
    trace->candidate_best = n_id_1;
    trace->valid = 1;
}

int lte_cell_measure_at(const float *i_samples, const float *q_samples,
                        size_t pair_count, double sample_rate,
                        const struct lte_cell *known, size_t frame_start,
                        int window, struct lte_cell *out,
                        struct lte_trace *trace) {
    struct pss_reference root;
    struct sss_fold fold[2];
    struct sss_weights weights;
    const struct sss_fold *first;
    double mine, other = 0.0, first_other = 0.0;
    float best = -1.0f;
    long expected, start, pss_at, strongest, shift;
    int lead, half, r, id, first_half;

    if (!i_samples || !q_samples || !known || !out || window < 0 ||
        window >= LTE_PSS_USEFUL_OFFSET ||
        pair_count < LTE_CELL_MEASURE_PAIRS ||
        fabs(sample_rate - LTE_SAMPLE_RATE_HZ) > 1.0)
        return 0;

    /* The timing, from every primary sequence there is. */
    expected = (long)(frame_start % LTE_HALF_FRAME_SAMPLES);
    if (expected + LTE_PSS_USEFUL_OFFSET >= LTE_HALF_FRAME_SAMPLES + window)
        expected -= LTE_HALF_FRAME_SAMPLES;
    pss_reference_at(known->n_id_2, known->frequency_offset_hz, sample_rate,
                     &root);
    start = expected;
    for (shift = -window; shift <= window; shift++) {
        long at = expected + LTE_PSS_USEFUL_OFFSET + shift;
        float score;
        if (at < 0)
            continue;
        score = pss_mean_at(i_samples, q_samples, pair_count, &root, at, 0.0);
        if (score > best) {
            best = score;
            start = expected + shift;
        }
    }

    /* The first half-frame whose two sequences are both in the block, and
       which half of the frame that is. */
    lead = known->extended_cp ? LTE_SSS_LEAD_EXTENDED : LTE_SSS_LEAD_NORMAL;
    pss_at = start + LTE_PSS_USEFUL_OFFSET;
    first_half = ((long)(frame_start % LTE_FRAME_SAMPLES) - expected) %
                         LTE_FRAME_SAMPLES != 0;
    if (pss_at < lead) {
        pss_at += LTE_HALF_FRAME_SAMPLES;
        first_half = !first_half;
    }
    strongest = pss_at;

    /* The identity, from every secondary one. */
    sss_weights_build(known->n_id_2, &weights);
    for (half = 0; half < 2; half++)
        sss_fold_half(i_samples, q_samples, pair_count, sample_rate,
                      known->frequency_offset_hz, &weights, half,
                      pss_at - lead + (half != first_half
                                           ? LTE_HALF_FRAME_SAMPLES : 0),
                      &fold[half]);
    first = &fold[first_half];
    if (!(first->magnitude > 0.0))
        return 0;
    mine = fold[0].score[known->n_id_1] + fold[1].score[known->n_id_1];
    for (id = 0; id < LTE_N_ID_1_COUNT; id++) {
        if (id == known->n_id_1)
            continue;
        if (fold[0].score[id] + fold[1].score[id] > other)
            other = fold[0].score[id] + fold[1].score[id];
        if (first->score[id] > first_other)
            first_other = first->score[id];
    }
    if (mine < LTE_MEASURE_SSS_RATIO * other)
        return 0;

    memset(out, 0, sizeof(*out));
    /* Subframe 0 begins this half-frame, or the next one. */
    start = pss_at - LTE_PSS_USEFUL_OFFSET +
            (first_half ? LTE_HALF_FRAME_SAMPLES : 0);
    if (start < 0)
        start += LTE_FRAME_SAMPLES;
    if ((size_t)start + LTE_SUBFRAME_SAMPLES > pair_count)
        return 0;
    out->detected = 1;
    out->pci = known->pci;
    out->n_id_1 = known->n_id_1;
    out->n_id_2 = known->n_id_2;
    out->extended_cp = known->extended_cp;
    out->integer_offset = known->integer_offset;
    out->half_frame = first_half;
    out->subframe0_start = (size_t)start;
    out->frequency_offset_hz = known->frequency_offset_hz;
    if (!known->extended_cp)
        out->frequency_offset_hz =
            refine_offset(i_samples, q_samples, sample_rate, known->pci,
                          out->subframe0_start, known->frequency_offset_hz);
    /* What was decided took every half-frame. What is reported is what the
       search reports, its strongest primary sequence and one half of the
       secondary ones, or the two could not be compared or averaged. */
    for (shift = pss_at; (size_t)shift + LTE_FFT_SIZE <= pair_count;
         shift += LTE_HALF_FRAME_SAMPLES) {
        float score = pss_score_at(i_samples, q_samples, (size_t)shift, &root);
        if (score > out->pss_correlation) {
            out->pss_correlation = score;
            strongest = shift;
        }
    }
    for (r = 0; r < LTE_N_ID_2_COUNT; r++) {
        float score;
        if (r == known->n_id_2)
            continue;
        pss_reference_at(r, known->frequency_offset_hz, sample_rate, &root);
        score = pss_score_at(i_samples, q_samples, (size_t)strongest, &root);
        if (score > out->pss_runner_up)
            out->pss_runner_up = score;
    }
    out->sss_correlation = (float)(first->score[known->n_id_1] /
                                   first->magnitude);
    out->sss_runner_up = (float)(first_other / first->magnitude);
    out->cp_score[known->extended_cp ? 1 : 0] = out->sss_correlation;
    out->cp_measured[known->extended_cp ? 1 : 0] = 1;
    if (trace)
        measured_trace(i_samples, q_samples, pair_count, known->n_id_2,
                       strongest, first, known->n_id_1, trace);
    return 1;
}


/* ------------------------------------------------------------------ */
/* Cell-specific reference signals.                                   */
/* ------------------------------------------------------------------ */

/*
 * Which symbol of a slot carries reference signals for a port, and with what
 * frequency shift (36.211 table 6.10.1.2-1). Returns 0 when that port has
 * nothing in that symbol.
 *
 * Ports 0 and 1 appear twice in a slot, at symbols 0 and 4, swapping shifts
 * between the two; ports 2 and 3 appear once, at symbol 1. The symbol numbers
 * are the normal cyclic prefix's -- the extended one has six symbols to a slot
 * and puts the second pair at symbol 3 -- and nothing in this file reads an
 * extended-prefix cell.
 */
static int crs_shift(int slot, int symbol, int port, int *v) {
    int slot_parity = slot % 2;
    if (port == 0 || port == 1) {
        int first = (port == 0) ? 0 : 3;
        if (symbol == 0) { *v = first; return 1; }
        if (symbol == 4) { *v = 3 - first; return 1; }
        return 0;
    }
    if (port == 2 && symbol == 1) { *v = 3 * slot_parity; return 1; }
    if (port == 3 && symbol == 1) { *v = 3 + 3 * slot_parity; return 1; }
    return 0;
}

int lte_crs_subcarriers(int pci, int slot, int symbol, int port,
                        int *indices) {
    int v, shift, first, m;
    if (!indices || pci < 0 || pci >= LTE_PCI_COUNT || port < 0 || port > 3)
        return 0;
    if (!crs_shift(slot, symbol, port, &v))
        return 0;
    /*
     * A reference signal sits every sixth subcarrier at an offset the cell
     * identity picks. The central 72 subcarriers start at a multiple of six
     * whatever the carrier's bandwidth -- 6 * (N_RB - 6) -- so the offset
     * within them is the same as the offset in the whole grid, and this holds
     * without knowing a bandwidth the MIB has not yet been read to learn.
     */
    shift = pci % 6;
    first = (v + shift) % 6;
    for (m = 0; m < LTE_PBCH_SUBCARRIERS / 6; m++)
        indices[m] = first + 6 * m;
    return LTE_PBCH_SUBCARRIERS / 6;
}

int lte_crs_sequence(int pci, int slot, int symbol, int port, int extended_cp,
                     float *real, float *imag) {
    /* The central twelve reference signals are always these twelve indices
       into the sequence: the sequence is laid out from the widest bandwidth
       the standard allows inwards, so the middle of the carrier lands in the
       same place whatever its real width. */
    const int central_first = 104;
    uint8_t c[2 * 116];
    uint32_t c_init;
    int v, m;

    if (!real || !imag || pci < 0 || pci >= LTE_PCI_COUNT ||
        port < 0 || port > 3)
        return 0;
    if (!crs_shift(slot, symbol, port, &v))
        return 0;

    c_init = (uint32_t)(1024 * (7 * (slot + 1) + symbol + 1) *
                        (2 * pci + 1) + 2 * pci + (extended_cp ? 0 : 1));
    lte_gold_sequence(c_init, 2 * 116, c);

    for (m = 0; m < LTE_PBCH_SUBCARRIERS / 6; m++) {
        int index = central_first + m;
        real[m] = (float)((1 - 2 * (int)c[2 * index]) / sqrt(2.0));
        imag[m] = (float)((1 - 2 * (int)c[2 * index + 1]) / sqrt(2.0));
    }
    return LTE_PBCH_SUBCARRIERS / 6;
}


/* ------------------------------------------------------------------ */
/* The broadcast channel's resource elements.                          */
/* ------------------------------------------------------------------ */

int lte_pbch_subcarrier(int index) {
    return (index < 36) ? index - 36 : index - 35;
}

/* Useful-part offset of one symbol of slot 1, from the start of subframe 0,
   under the normal cyclic prefix. */
static size_t slot1_useful_offset(int symbol) {
    if (symbol == 0)
        return LTE_SLOT_SAMPLES + LTE_CP_FIRST_SAMPLES;
    return LTE_SLOT_SAMPLES + LTE_CP_FIRST_SAMPLES + LTE_FFT_SIZE +
           (size_t)(symbol - 1) * (LTE_CP_REST_SAMPLES + LTE_FFT_SIZE) +
           LTE_CP_REST_SAMPLES;
}

/* Frequency-interpolate a channel estimate taken every sixth subcarrier out
   to all 72, holding the end values past the outermost reference. */
static void interpolate_channel(const int *positions, int count,
                                const float *taken_re, const float *taken_im,
                                float *out_re, float *out_im) {
    int index, k;
    for (index = 0; index < LTE_PBCH_SUBCARRIERS; index++) {
        if (index <= positions[0]) {
            out_re[index] = taken_re[0];
            out_im[index] = taken_im[0];
            continue;
        }
        if (index >= positions[count - 1]) {
            out_re[index] = taken_re[count - 1];
            out_im[index] = taken_im[count - 1];
            continue;
        }
        for (k = 0; k < count - 1; k++) {
            if (index >= positions[k] && index <= positions[k + 1]) {
                float span = (float)(positions[k + 1] - positions[k]);
                float t = (float)(index - positions[k]) / span;
                out_re[index] = taken_re[k] * (1.0f - t) + taken_re[k + 1] * t;
                out_im[index] = taken_im[k] * (1.0f - t) + taken_im[k + 1] * t;
                break;
            }
        }
    }
}

/* The central 72 subcarriers of one symbol of slot 1, with the frequency
   offset taken out. */
/* The central 72 subcarriers of whichever symbol begins at `useful_start`. */
static void read_symbol_at(const float *i_samples, const float *q_samples,
                           size_t useful_start, double offset_hz,
                           double sample_rate, float *row_re, float *row_im) {
    float full_re[LTE_FFT_SIZE], full_im[LTE_FFT_SIZE];
    int index;
    symbol_fft_corrected(i_samples, q_samples, useful_start, 0, offset_hz,
                         sample_rate, full_re, full_im);
    for (index = 0; index < LTE_PBCH_SUBCARRIERS; index++) {
        int bin = lte_subcarrier_bin(lte_pbch_subcarrier(index));
        row_re[index] = full_re[bin];
        row_im[index] = full_im[bin];
    }
}

static void read_slot1_symbol(const float *i_samples, const float *q_samples,
                              size_t subframe0_start, int symbol,
                              double offset_hz, double sample_rate,
                              float *row_re, float *row_im) {
    float full_re[LTE_FFT_SIZE], full_im[LTE_FFT_SIZE];
    int index;
    symbol_fft_corrected(i_samples, q_samples,
                         subframe0_start + slot1_useful_offset(symbol), 0,
                         offset_hz, sample_rate, full_re, full_im);
    for (index = 0; index < LTE_PBCH_SUBCARRIERS; index++) {
        int bin = lte_subcarrier_bin(lte_pbch_subcarrier(index));
        row_re[index] = full_re[bin];
        row_im[index] = full_im[bin];
    }
}

/* One port's channel across the broadcast channel's 72 subcarriers, measured
   from the reference signals of one symbol and interpolated between them.
   Returns 0 when the port has no reference signal in that symbol. */
static int estimate_port(const float *row_re, const float *row_im,
                         int pci, int symbol, int port,
                         float *out_re, float *out_im) {
    int positions[LTE_PBCH_SUBCARRIERS / 6];
    float ref_re[LTE_PBCH_SUBCARRIERS / 6], ref_im[LTE_PBCH_SUBCARRIERS / 6];
    float taken_re[LTE_PBCH_SUBCARRIERS / 6], taken_im[LTE_PBCH_SUBCARRIERS / 6];
    int count, m;

    count = lte_crs_subcarriers(pci, 1, symbol, port, positions);
    if (count <= 0)
        return 0;
    if (lte_crs_sequence(pci, 1, symbol, port, 0, ref_re, ref_im) <= 0)
        return 0;

    for (m = 0; m < count; m++) {
        int k = positions[m];
        /* The reference symbols have unit magnitude, so dividing by one is
           multiplying by its conjugate. */
        taken_re[m] = row_re[k] * ref_re[m] + row_im[k] * ref_im[m];
        taken_im[m] = row_im[k] * ref_re[m] - row_re[k] * ref_im[m];
    }
    interpolate_channel(positions, count, taken_re, taken_im, out_re, out_im);
    return 1;
}

/*
 * A second, far finer reading of the frequency error, from the reference
 * signals rather than from PSS.
 *
 * PSS measures the offset from the phase turned across 64 samples, which is
 * all a detector has before it knows anything at all; 64 samples is a short
 * lever and the answer scatters by several hundred hertz at the levels a real
 * antenna gives. Once the cell identity is known, the reference signals of
 * slot 1 can be read at symbol 0 and again at symbol 4 -- 548 samples apart,
 * eight times the lever, and twenty-four known symbols to average rather than
 * one correlation peak. It stays unambiguous to +-1.75 kHz, which covers
 * where PSS leaves off with room to spare.
 *
 * The two symbols do not put a port's references on the same subcarriers --
 * ports 0 and 1 swap shifts between them -- so each is interpolated across
 * the whole width first and the two are compared there. Comparing them where
 * they were measured would read the channel's own slope as a frequency error.
 */
static double refine_offset(const float *i_samples, const float *q_samples,
                            double sample_rate, int pci,
                            size_t subframe0_start, double coarse) {
    const int lag = 4 * (LTE_CP_REST_SAMPLES + LTE_FFT_SIZE);
    float early_row_re[LTE_PBCH_SUBCARRIERS], early_row_im[LTE_PBCH_SUBCARRIERS];
    float late_row_re[LTE_PBCH_SUBCARRIERS], late_row_im[LTE_PBCH_SUBCARRIERS];
    double sum_re = 0.0, sum_im = 0.0;
    int port;

    read_slot1_symbol(i_samples, q_samples, subframe0_start, 0, coarse,
                      sample_rate, early_row_re, early_row_im);
    read_slot1_symbol(i_samples, q_samples, subframe0_start, 4, coarse,
                      sample_rate, late_row_re, late_row_im);

    for (port = 0; port < 2; port++) {
        float early_re[LTE_PBCH_SUBCARRIERS], early_im[LTE_PBCH_SUBCARRIERS];
        float late_re[LTE_PBCH_SUBCARRIERS], late_im[LTE_PBCH_SUBCARRIERS];
        int k;
        if (!estimate_port(early_row_re, early_row_im, pci, 0, port,
                           early_re, early_im))
            continue;
        if (!estimate_port(late_row_re, late_row_im, pci, 4, port,
                           late_re, late_im))
            continue;
        for (k = 0; k < LTE_PBCH_SUBCARRIERS; k++) {
            sum_re += (double)late_re[k] * early_re[k] +
                      (double)late_im[k] * early_im[k];
            sum_im += (double)late_im[k] * early_re[k] -
                      (double)late_re[k] * early_im[k];
        }
    }

    if (sum_re == 0.0 && sum_im == 0.0)
        return coarse;
    return coarse + atan2(sum_im, sum_re) * sample_rate /
                    (2.0 * M_PI * (double)lag);
}

/* Two received elements and the two channels they crossed, undone. The
   Alamouti pair of a space-frequency block code: each output is the sum of
   two matched filters, and the interference between them cancels. */
static void alamouti(float r0re, float r0im, float r1re, float r1im,
                     float h0re, float h0im, float h1re, float h1im,
                     float *x0re, float *x0im, float *x1re, float *x1im) {
    /* x0 = conj(h0) * r0 + h1 * conj(r1) */
    *x0re = h0re * r0re + h0im * r0im + h1re * r1re + h1im * r1im;
    *x0im = h0re * r0im - h0im * r0re + h1im * r1re - h1re * r1im;
    /*
     * x1 = conj(h0) * r1 - h1 * conj(r0)
     *
     * Note which received element goes with which channel: x0 is recovered
     * from r0 against h0, and x1 from *r1* against h0. Writing the second the
     * other way round -- conj(h1) * r0 - h0 * conj(r1) -- is algebraically
     * tempting and evaluates to **-conj(x1)**, which inverts the real part
     * and so flips one bit of every second symbol. That is what this was for
     * as long as it existed.
     *
     * It stayed invisible because nothing that mattered depended on it. The
     * synthetic round trip shares the convention with its own encoder, and on
     * air the port hypotheses are tried in the order 1, 2, 4 and stop at the
     * first that fits -- so a two-port cell strong enough to decode with
     * single-port combining never reached this code, and the only cell that
     * needs it is the four-port one that has never decoded.
     */
    *x1re = h0re * r1re + h0im * r1im - h1re * r0re - h1im * r0im;
    *x1im = h0re * r1im - h0im * r1re - h1im * r0re + h1re * r0im;
}

int lte_reference_power(const float *i_samples, const float *q_samples,
                        size_t pair_count, double sample_rate,
                        float sample_full_scale, const struct lte_cell *cell,
                        struct lte_reference_power *out) {
    float row_re[LTE_PBCH_SUBCARRIERS], row_im[LTE_PBCH_SUBCARRIERS];
    int positions[LTE_PBCH_SUBCARRIERS / 6];
    double reference = 0.0, total = 0.0, residual = 0.0, full_scale;
    int refs = 0, frames = 0, residuals = 0, count, m, k;
    const int blocks = LTE_PBCH_SUBCARRIERS / 12;

    if (!cell || !out || !i_samples || !q_samples)
        return 0;
    if (fabs(sample_rate - LTE_SAMPLE_RATE_HZ) > 1.0)
        return 0;
    /* The reference positions are the normal prefix's, and nothing here reads
       an extended-prefix cell. */
    if (cell->extended_cp)
        return 0;
    count = lte_crs_subcarriers(cell->pci, 1, 0, 0, positions);
    if (count <= 0)
        return 0;

    while (1) {
        size_t at = cell->subframe0_start +
                    (size_t)frames * (size_t)LTE_FRAME_SAMPLES;
        if (at + LTE_SUBFRAME_SAMPLES > pair_count)
            break;
        /*
         * Symbol 0 of slot 1 carries port 0's references, and the standard
         * measures the carrier's power on a symbol that does -- so the two
         * come off the same samples and their ratio is a ratio of one
         * measurement, not of two taken at different moments.
         */
        read_slot1_symbol(i_samples, q_samples, at, 0,
                          cell->frequency_offset_hz, sample_rate,
                          row_re, row_im);
        for (m = 0; m < count; m++) {
            int p = positions[m];
            reference += (double)row_re[p] * row_re[p] +
                         (double)row_im[p] * row_im[p];
            refs++;
        }
        /*
         * Noise, measured where nothing is transmitted.
         *
         * 36.211 clause 6.11.1.2 reserves the five resource elements either
         * side of the primary and secondary sequences and sends nothing on
         * them, so their power is noise and interference with no channel in
         * the way. srsRAN offers the same measurement as
         * SRSRAN_NOISE_ALG_EMPTY_SC and it is the right one here.
         *
         * Two estimators built from the *references* were tried first and
         * both are recorded in the ticket, because they are the obvious
         * approach and they do not work at this spacing. Differencing each
         * reference against its neighbours -- srsRAN's estimate_noise_pilots,
         * and with equal weights a second difference -- cancels a channel
         * that is linear in the complex plane, and a channel is not: a delay
         * is A*exp(-j*theta*m), whose second difference is
         * -4*A*sin^2(theta/2). References sit 90 kHz apart, so a microsecond
         * of delay leaves about ten decibels below the signal and the floor
         * becomes the channel rather than the noise. De-rotating the mean
         * delay first, which is what the second attempt did, removes the
         * slope and not the curvature. Measured on air: -17.8 dB and then
         * +3.2 dB of RS-SINR for a cell decoding nine tenths of its
         * messages.
         */
        {
            float sync_re[LTE_PBCH_SUBCARRIERS];
            float sync_im[LTE_PBCH_SUBCARRIERS];
            read_symbol_at(i_samples, q_samples, at + LTE_PSS_USEFUL_OFFSET,
                           cell->frequency_offset_hz, sample_rate, sync_re,
                           sync_im);
            for (k = 0; k < LTE_PBCH_SUBCARRIERS; k++) {
                int sc = lte_pbch_subcarrier(k);
                if (sc < 0)
                    sc = -sc;
                if (sc < LTE_SYNC_SUBCARRIERS / 2 + 1)
                    continue;
                residual += (double)sync_re[k] * sync_re[k] +
                            (double)sync_im[k] * sync_im[k];
                residuals++;
            }
        }
        for (k = 0; k < LTE_PBCH_SUBCARRIERS; k++)
            total += (double)row_re[k] * row_re[k] +
                     (double)row_im[k] * row_im[k];
        frames++;
    }
    if (!frames || !refs || !(reference > 0.0) || !(total > 0.0))
        return 0;

    /* RSRP is per reference element; RSSI is the whole measured bandwidth,
       per frame, which is what makes N * RSRP / RSSI dimensionless. */
    reference /= (double)refs;
    total /= (double)frames;
    /*
     * And into decibels *of full scale*, which takes an explicit reference
     * because neither end of this chain is normalised: a sample arrives in the
     * device's own counts, so its full-scale amplitude is whatever the profile
     * says the ADC rails at, and the transform has no 1/N in it, so a
     * full-scale complex sinusoid sitting in one subcarrier arrives with
     * magnitude `sample_full_scale * LTE_FFT_SIZE`.
     *
     * Without this the numbers come out around +48 for a strong cell, and a
     * positive dBFS is not a strong signal, it is a wrong unit. The same
     * divisor is applied to both, so **RSRQ is unaffected either way** -- and
     * so are the RS-SINR, the cell ranking in `lte_cell_search_all` and the
     * noise removal in `lte_channel_shape`, all of which are ratios through
     * one chain. Only these two dBFS readings depend on the number at all.
     */
    full_scale = (double)sample_full_scale * (double)LTE_FFT_SIZE;
    full_scale *= full_scale;
    out->rsrp_dbfs = (float)(10.0 * log10(reference / full_scale));
    out->rssi_dbfs = (float)(10.0 * log10(total / full_scale));
    out->rsrq_db = (float)(10.0 * log10((double)blocks * reference / total));
    if (residuals > 0 && residual > 0.0) {
        /*
         * The reference power carries the noise with it -- it is the power of
         * what arrived, not of what was sent -- so the signal is what is left
         * after taking the noise out. srsRAN reports rsrp/noise directly,
         * which is (S+N)/N and reads 0 dB where this reads a floor; the
         * subtraction costs nothing and means a clean signal and a silent one
         * do not both come back as small positive numbers.
         */
        double noise = residual / (double)residuals;
        double signal = reference - noise;
        out->noise_dbfs = (float)(10.0 * log10(noise / full_scale));
        out->sinr_db = signal > 0.0
                           ? (float)(10.0 * log10(signal / noise))
                           : -99.0f;
    } else {
        out->noise_dbfs = 0.0f;
        out->sinr_db = -99.0f;
    }
    out->resource_blocks = blocks;
    out->references = refs;
    return 1;
}

int lte_port_coherence(const float *i_samples, const float *q_samples,
                       size_t pair_count, double sample_rate,
                       const struct lte_cell *cell,
                       float coherence[LTE_PORT_COUNT]) {
    float row_re[LTE_PBCH_SUBCARRIERS], row_im[LTE_PBCH_SUBCARRIERS];
    float ref_re[LTE_PBCH_SUBCARRIERS / 6], ref_im[LTE_PBCH_SUBCARRIERS / 6];
    int positions[LTE_PBCH_SUBCARRIERS / 6];
    int port;

    if (!cell || !coherence || !i_samples || !q_samples)
        return 0;
    if (fabs(sample_rate - LTE_SAMPLE_RATE_HZ) > 1.0)
        return 0;
    if (cell->extended_cp)
        return 0;
    if (cell->subframe0_start + LTE_SUBFRAME_SAMPLES > pair_count)
        return 0;

    for (port = 0; port < LTE_PORT_COUNT; port++) {
        /* Ports 0 and 1 have references in symbol 0 of the slot, ports 2 and
           3 in symbol 1; those are the only two of the four that carry any. */
        int symbol = port < 2 ? 0 : 1;
        double tr[LTE_PBCH_SUBCARRIERS / 6], ti[LTE_PBCH_SUBCARRIERS / 6];
        double sr = 0.0, si = 0.0, mag = 0.0;
        int count, m;

        coherence[port] = 0.0f;
        read_slot1_symbol(i_samples, q_samples, cell->subframe0_start, symbol,
                          cell->frequency_offset_hz, sample_rate,
                          row_re, row_im);
        count = lte_crs_subcarriers(cell->pci, 1, symbol, port, positions);
        if (count <= 0)
            continue;
        if (lte_crs_sequence(cell->pci, 1, symbol, port, 0, ref_re,
                             ref_im) <= 0)
            continue;
        for (m = 0; m < count; m++) {
            int k = positions[m];
            /* Unit magnitude, so dividing is multiplying by the conjugate. */
            tr[m] = (double)row_re[k] * ref_re[m] +
                    (double)row_im[k] * ref_im[m];
            ti[m] = (double)row_im[k] * ref_re[m] -
                    (double)row_re[k] * ref_im[m];
        }
        for (m = 0; m + 1 < count; m++) {
            /* t[m+1] * conj(t[m]): one step of the channel's phase ramp. */
            double dr = tr[m + 1] * tr[m] + ti[m + 1] * ti[m];
            double di = ti[m + 1] * tr[m] - tr[m + 1] * ti[m];
            sr += dr;
            si += di;
            mag += sqrt(dr * dr + di * di);
        }
        if (mag > 0.0)
            coherence[port] = (float)(sqrt(sr * sr + si * si) / mag);
    }
    return 1;
}

int lte_cell_search_all(const float *i_samples, const float *q_samples,
                        size_t pair_count, double sample_rate,
                        float sample_full_scale, struct lte_cell *cells,
                        int max, struct lte_trace *trace) {
    struct lte_cell candidates[LTE_MAX_CELLS_PER_CARRIER];
    float power[LTE_MAX_CELLS_PER_CARRIER];
    int measured[LTE_MAX_CELLS_PER_CARRIER];
    float coherence[LTE_PORT_COUNT];
    int found = 0, chosen, step, a, b;

    if (!cells || max <= 0)
        return 0;
    chosen = search_roots(i_samples, q_samples, pair_count, sample_rate,
                          candidates, trace);
    if (chosen < 0) {
        cells[0] = candidates[0];
        return 0;
    }

    /* The chosen one first, so that a caller with room for one gets it. */
    for (step = 0; step < LTE_MAX_CELLS_PER_CARRIER && found < max;
         step++) {
        int r = (chosen + step) % LTE_MAX_CELLS_PER_CARRIER;
        struct lte_cell cell = candidates[r];
        struct lte_reference_power p;
        if (!cell.detected)
            continue;
        /*
         * And the identity has to predict something it was not fitted to.
         *
         * The gates inside cell_from_pss are not enough here, and the reason
         * is structural: the secondary sequences of different N_ID_2 are the
         * same two m-sequences at different shifts, so a strong cell's
         * correlates well enough with another root's candidates to clear a
         * correlation and a margin. A single-cell buffer duly reported two.
         *
         * A cell's reference signals are a different prediction altogether --
         * a sequence over the whole block, keyed on the full identity -- so a
         * PCI that came out of a lucky secondary correlation does not read
         * them coherently. This is the same measurement the antenna-port
         * chart draws, used as a gate.
         */
        /*
         * And it is a gate on the *neighbours*, not on the cell the carrier
         * is about. `lte_cell_search` admits the cell it chooses on the
         * primary and secondary sequences, asking for coherence only where
         * the second is in doubt, and every other caller in this program takes
         * that answer. Applying
         * a further gate here to that same cell made this path able to report
         * **fewer** cells than the single-cell path does on the same buffer:
         * on 1 of 40 synthetic carriers holding two equal cells it returned
         * *none*, having detected both roots and read the right identity for
         * each, because two co-channel cells depress each other's reference
         * coherence and both landed under 0.55. Reporting nothing there is
         * worse than reporting one, and it is not what the gate is for --
         * `test_one_cell_stays_one` says what it is for, and that is a second
         * identity invented out of a root that did not match.
         *
         * So the chosen cell is admitted on the single-cell path's terms
         * and the others must earn their place. The invariant that buys is
         * worth stating: this function never returns fewer cells than
         * `lte_cell_search` would, which `check-lte-dsp` asserts over a
         * population of carriers.
         */
        if (r != chosen &&
            (!lte_port_coherence(i_samples, q_samples, pair_count, sample_rate,
                                 &cell, coherence) ||
             coherence[0] < LTE_PORT_COHERENCE_PRESENT))
            continue;
        cells[found] = cell;
        measured[found] = lte_reference_power(i_samples, q_samples, pair_count,
                                              sample_rate, sample_full_scale,
                                              &cell, &p);
        power[found] = measured[found] ? p.rsrp_dbfs : 0.0f;
        found++;
    }

    /* Strongest first. Six entries at most, so the sort is the obvious one
       and its cost is not worth a thought. */
    for (a = 0; a < found; a++) {
        for (b = a + 1; b < found; b++) {
            int swap;
            if (measured[a] != measured[b])
                swap = measured[b] && !measured[a];
            else
                swap = measured[a] && power[b] > power[a];
            if (swap) {
                struct lte_cell tc = cells[a];
                float tp = power[a];
                int tm = measured[a];
                cells[a] = cells[b]; power[a] = power[b];
                measured[a] = measured[b];
                cells[b] = tc; power[b] = tp; measured[b] = tm;
            }
        }
    }
    return found;
}

/* The channel each of one port's references saw, in one symbol of slot 1. */
static int reference_channel(const float *i_samples, const float *q_samples,
                             double sample_rate, const struct lte_cell *cell,
                             int symbol, int port, int *positions,
                             double *out_re, double *out_im) {
    float row_re[LTE_PBCH_SUBCARRIERS], row_im[LTE_PBCH_SUBCARRIERS];
    float ref_re[LTE_PBCH_SUBCARRIERS / 6], ref_im[LTE_PBCH_SUBCARRIERS / 6];
    int count, m;

    count = lte_crs_subcarriers(cell->pci, 1, symbol, port, positions);
    if (count <= 0)
        return 0;
    if (lte_crs_sequence(cell->pci, 1, symbol, port, 0, ref_re, ref_im) <= 0)
        return 0;
    read_slot1_symbol(i_samples, q_samples, cell->subframe0_start, symbol,
                      cell->frequency_offset_hz, sample_rate, row_re, row_im);
    for (m = 0; m < count; m++) {
        int k = positions[m];
        out_re[m] = (double)row_re[k] * ref_re[m] +
                    (double)row_im[k] * ref_im[m];
        out_im[m] = (double)row_im[k] * ref_re[m] -
                    (double)row_re[k] * ref_im[m];
    }
    return count;
}

int lte_own_reference_power(const float *i_samples, const float *q_samples,
                            size_t pair_count, double sample_rate,
                            float sample_full_scale,
                            const struct lte_cell *cell, float *rsrp_dbfs) {
    static const int symbols[] = {0, 4};
    double re[LTE_PBCH_SUBCARRIERS / 6], im[LTE_PBCH_SUBCARRIERS / 6];
    int places[LTE_PBCH_SUBCARRIERS / 6];
    double sum_re = 0.0, sum_im = 0.0, full_scale;
    struct lte_cell at;
    int steps = 0, k, m;

    if (!cell || !rsrp_dbfs || !i_samples || !q_samples || cell->extended_cp ||
        fabs(sample_rate - LTE_SAMPLE_RATE_HZ) > 1.0)
        return 0;
    for (at = *cell; at.subframe0_start + LTE_SUBFRAME_SAMPLES <= pair_count;
         at.subframe0_start += LTE_FRAME_SAMPLES)
        for (k = 0; k < 2; k++) {
            int count = reference_channel(i_samples, q_samples, sample_rate,
                                          &at, symbols[k], 0, places, re, im);

            for (m = 0; m + 1 < count; m++) {
                sum_re += re[m + 1] * re[m] + im[m + 1] * im[m];
                sum_im += im[m + 1] * re[m] - re[m + 1] * im[m];
                steps++;
            }
        }
    if (!steps || (sum_re == 0.0 && sum_im == 0.0))
        return 0;
    full_scale = (double)sample_full_scale * LTE_FFT_SIZE;
    *rsrp_dbfs = (float)(10.0 * log10(sqrt(sum_re * sum_re + sum_im * sum_im) /
                                      steps / (full_scale * full_scale)));
    return 1;
}

int lte_channel_shape(const float *i_samples, const float *q_samples,
                      size_t pair_count, double sample_rate,
                      float sample_full_scale, const struct lte_cell *cell,
                      struct lte_channel_shape *out) {
    double a_re[LTE_PBCH_SUBCARRIERS / 6], a_im[LTE_PBCH_SUBCARRIERS / 6];
    double b_re[LTE_PBCH_SUBCARRIERS / 6], b_im[LTE_PBCH_SUBCARRIERS / 6];
    int pa[LTE_PBCH_SUBCARRIERS / 6], pb[LTE_PBCH_SUBCARRIERS / 6];
    struct lte_reference_power power;
    double sr = 0.0, si = 0.0, mean, spread = 0.0;
    double dr = 0.0, di = 0.0, seconds;
    int count, other, m, steps = 0, pairs = 0, shift;

    if (!cell || !out || !i_samples || !q_samples)
        return 0;
    if (fabs(sample_rate - LTE_SAMPLE_RATE_HZ) > 1.0)
        return 0;
    if (cell->extended_cp)
        return 0;
    if (cell->subframe0_start + LTE_SUBFRAME_SAMPLES > pair_count)
        return 0;
    memset(out, 0, sizeof(*out));

    count = reference_channel(i_samples, q_samples, sample_rate, cell, 0, 0,
                              pa, a_re, a_im);
    if (count < 3)
        return 0;

    /* The mean step across frequency: the delay. */
    for (m = 0; m + 1 < count; m++) {
        sr += a_re[m + 1] * a_re[m] + a_im[m + 1] * a_im[m];
        si += a_im[m + 1] * a_re[m] - a_re[m + 1] * a_im[m];
        steps++;
    }
    if (!steps || (sr == 0.0 && si == 0.0))
        return 0;
    mean = atan2(si, sr);
    out->delay_ns = (float)(mean / (2.0 * M_PI) *
                            ((double)LTE_FFT_SIZE / 6.0) / sample_rate * 1e9);
    out->references = steps;

    /* And how far the individual steps sit from it. */
    for (m = 0; m + 1 < count; m++) {
        double pr = a_re[m + 1] * a_re[m] + a_im[m + 1] * a_im[m];
        double pi_ = a_im[m + 1] * a_re[m] - a_re[m + 1] * a_im[m];
        double d = atan2(pi_, pr) - mean;
        while (d > M_PI)
            d -= 2.0 * M_PI;
        while (d < -M_PI)
            d += 2.0 * M_PI;
        spread += d * d;
    }
    spread /= (double)steps;
    /*
     * Take the noise out. A step is the difference of two estimates, each
     * carrying about 1/sqrt(2*rho) of phase error, so 1/rho of this variance
     * is the receiver rather than the channel. Below that there is nothing to
     * report and the answer is zero, not a small positive number.
     */
    if (lte_reference_power(i_samples, q_samples, pair_count, sample_rate,
                            sample_full_scale,
                            cell, &power) && power.sinr_db > -90.0f) {
        double rho = pow(10.0, (double)power.sinr_db / 10.0);
        if (rho > 0.0)
            spread -= 1.0 / rho;
    }
    if (spread < 0.0)
        spread = 0.0;
    out->delay_spread_ns = (float)(sqrt(spread) / (2.0 * M_PI) *
                                   ((double)LTE_FFT_SIZE / 6.0) /
                                   sample_rate * 1e9);

    /*
     * Symbol 4 carries port 0's references again, at the other shift. Which
     * side of symbol 0's they fall on depends on the cell identity, so the
     * bracketing pair is chosen from the positions rather than assumed.
     */
    other = reference_channel(i_samples, q_samples, sample_rate, cell, 4, 0,
                              pb, b_re, b_im);
    if (other >= 2) {
        shift = pb[0] - pa[0];
        for (m = 0; m < other; m++) {
            int lo = shift > 0 ? m : m - 1;
            double mr, mi, cr, ci;
            if (lo < 0 || lo + 1 >= count)
                continue;
            /* The sum of the two either side: its phase is the midpoint's,
               which is where this reference sits. */
            mr = a_re[lo] + a_re[lo + 1];
            mi = a_im[lo] + a_im[lo + 1];
            cr = b_re[m] * mr + b_im[m] * mi;
            ci = b_im[m] * mr - b_re[m] * mi;
            dr += cr;
            di += ci;
            pairs++;
        }
    }
    if (pairs > 0 && (dr != 0.0 || di != 0.0)) {
        /* Exactly how far apart the two readings are, taken from the same
           arithmetic that located them rather than from a symbol count. */
        seconds = (double)(slot1_useful_offset(4) - slot1_useful_offset(0)) /
                  sample_rate;
        out->drift_hz = (float)(atan2(di, dr) / (2.0 * M_PI) / seconds);
    }
    return 1;
}

int lte_pbch_soft_bits(const float *i_samples, const float *q_samples,
                       size_t pair_count, double sample_rate,
                       const struct lte_cell *cell, size_t subframe0_start,
                       int antenna_ports, float *soft_bits,
                       struct lte_trace *trace) {
    float grid_re[LTE_PBCH_SYMBOLS][LTE_PBCH_SUBCARRIERS];
    float grid_im[LTE_PBCH_SYMBOLS][LTE_PBCH_SUBCARRIERS];
    float channel_re[4][LTE_PBCH_SUBCARRIERS];
    float channel_im[4][LTE_PBCH_SUBCARRIERS];
    /* The resource elements the broadcast channel actually uses, and where in
       the grid each came from, in the order the standard maps them. */
    float re_re[LTE_PBCH_RESOURCE_ELEMENTS], re_im[LTE_PBCH_RESOURCE_ELEMENTS];
    int re_index[LTE_PBCH_RESOURCE_ELEMENTS];
    int shift, count = 0;
    int symbol, index, port, out = 0;

    if (!cell || !soft_bits || !i_samples || !q_samples)
        return 0;
    if (fabs(sample_rate - LTE_SAMPLE_RATE_HZ) > 1.0)
        return 0;
    if (antenna_ports != 1 && antenna_ports != 2 && antenna_ports != 4)
        return 0;
    /*
     * The extended cyclic prefix puts a third reference symbol inside the
     * broadcast channel and shortens it to 432 bits. No commercial FDD cell
     * uses it, and pretending to decode one would mean writing a second
     * mapping nothing could be checked against; the cell search reports the
     * prefix it found and this declines the ones it cannot read.
     */
    if (cell->extended_cp)
        return 0;
    if (subframe0_start + LTE_SUBFRAME_SAMPLES > pair_count)
        return 0;

    for (symbol = 0; symbol < LTE_PBCH_SYMBOLS; symbol++)
        read_slot1_symbol(i_samples, q_samples, subframe0_start, symbol,
                          cell->frequency_offset_hz, sample_rate,
                          grid_re[symbol], grid_im[symbol]);

    /* Ports 0 and 1 are measured in the first symbol, ports 2 and 3 in the
       second -- the only symbols of the four that carry references at all. */
    for (port = 0; port < 4; port++)
        if (!estimate_port(grid_re[port < 2 ? 0 : 1], grid_im[port < 2 ? 0 : 1],
                           cell->pci, port < 2 ? 0 : 1, port,
                           channel_re[port], channel_im[port]))
            return 0;

    if (trace) {
        /* The channel one port measured, relative to its own mean, which is
           what makes two captures comparable. A deep notch here is why a
           block does not decode, and nothing else on the screen shows it. */
        double mean = 0.0;
        int k;
        for (k = 0; k < LTE_PBCH_SUBCARRIERS; k++)
            mean += sqrt((double)channel_re[0][k] * channel_re[0][k] +
                         (double)channel_im[0][k] * channel_im[0][k]);
        mean /= LTE_PBCH_SUBCARRIERS;
        for (k = 0; k < LTE_PBCH_SUBCARRIERS; k++) {
            double m = sqrt((double)channel_re[0][k] * channel_re[0][k] +
                            (double)channel_im[0][k] * channel_im[0][k]);
            trace->channel_db[k] = (mean > 0.0 && m > 0.0)
                                       ? (float)(20.0 * log10(m / mean))
                                       : -40.0f;
        }
        trace->channel_count = LTE_PBCH_SUBCARRIERS;
    }

    /*
     * Collect the elements the broadcast channel is mapped to: increasing
     * subcarrier first, then symbol, skipping every subcarrier a reference
     * signal could occupy. "Could" is the point -- the mapping leaves room for
     * four ports whatever the cell transmits on, so a one-port cell has the
     * same holes as a four-port one and a receiver need not know which it is
     * before it can find the bits.
     */
    shift = cell->pci % 6;
    for (symbol = 0; symbol < LTE_PBCH_SYMBOLS; symbol++) {
        for (index = 0; index < LTE_PBCH_SUBCARRIERS; index++) {
            if (symbol < 2 && index % 3 == shift % 3)
                continue;
            if (count >= LTE_PBCH_RESOURCE_ELEMENTS)
                return 0;
            re_re[count] = grid_re[symbol][index];
            re_im[count] = grid_im[symbol][index];
            re_index[count] = index;
            count++;
        }
    }
    if (count != LTE_PBCH_RESOURCE_ELEMENTS)
        return 0;

    if (antenna_ports == 1) {
        int n;
        for (n = 0; n < count; n++) {
            int k = re_index[n];
            float hr = channel_re[0][k], hi = channel_im[0][k];
            /* Matched filter: conj(h) * r. Its magnitude carries how much the
               channel was worth there, which is exactly the confidence a soft
               bit should have. */
            soft_bits[out++] = hr * re_re[n] + hi * re_im[n];
            soft_bits[out++] = hr * re_im[n] - hi * re_re[n];
        }
    } else if (antenna_ports == 2) {
        int n;
        for (n = 0; n + 1 < count; n += 2) {
            int k0 = re_index[n], k1 = re_index[n + 1];
            float h0re = 0.5f * (channel_re[0][k0] + channel_re[0][k1]);
            float h0im = 0.5f * (channel_im[0][k0] + channel_im[0][k1]);
            float h1re = 0.5f * (channel_re[1][k0] + channel_re[1][k1]);
            float h1im = 0.5f * (channel_im[1][k0] + channel_im[1][k1]);
            float x0re, x0im, x1re, x1im;
            alamouti(re_re[n], re_im[n], re_re[n + 1], re_im[n + 1],
                     h0re, h0im, h1re, h1im, &x0re, &x0im, &x1re, &x1im);
            soft_bits[out++] = x0re;
            soft_bits[out++] = x0im;
            soft_bits[out++] = x1re;
            soft_bits[out++] = x1im;
        }
    } else {
        int n;
        for (n = 0; n + 3 < count; n += 4) {
            /* Four ports alternate: the first pair of elements is carried by
               ports 0 and 2, the second by ports 1 and 3. */
            int pair, base[2] = { 0, 1 }, other[2] = { 2, 3 };
            for (pair = 0; pair < 2; pair++) {
                int a = n + 2 * pair, b = a + 1;
                int ka = re_index[a], kb = re_index[b];
                int p0 = base[pair], p1 = other[pair];
                float h0re = 0.5f * (channel_re[p0][ka] + channel_re[p0][kb]);
                float h0im = 0.5f * (channel_im[p0][ka] + channel_im[p0][kb]);
                float h1re = 0.5f * (channel_re[p1][ka] + channel_re[p1][kb]);
                float h1im = 0.5f * (channel_im[p1][ka] + channel_im[p1][kb]);
                float x0re, x0im, x1re, x1im;
                alamouti(re_re[a], re_im[a], re_re[b], re_im[b],
                         h0re, h0im, h1re, h1im, &x0re, &x0im, &x1re, &x1im);
                soft_bits[out++] = x0re;
                soft_bits[out++] = x0im;
                soft_bits[out++] = x1re;
                soft_bits[out++] = x1im;
            }
        }
    }

    if (out != LTE_PBCH_SOFT_BITS)
        return 0;

    if (trace) {
        /* Scaled so the typical point sits at the unit circle, which is what
           the constellation component expects and what makes a cloud
           distinguishable from four corners by eye. */
        double mean = 0.0;
        int k;
        for (k = 0; k < LTE_PBCH_RESOURCE_ELEMENTS; k++)
            mean += sqrt((double)soft_bits[2 * k] * soft_bits[2 * k] +
                         (double)soft_bits[2 * k + 1] * soft_bits[2 * k + 1]);
        mean /= LTE_PBCH_RESOURCE_ELEMENTS;
        if (mean <= 0.0)
            mean = 1.0;
        for (k = 0; k < LTE_PBCH_RESOURCE_ELEMENTS; k++) {
            trace->element_i[k] = (float)(soft_bits[2 * k] / mean * 0.7071);
            trace->element_q[k] = (float)(soft_bits[2 * k + 1] / mean * 0.7071);
            trace->element_bit[k] = (unsigned char)(soft_bits[2 * k] > 0.0f
                                                        ? 0 : 1);
        }
        trace->element_count = LTE_PBCH_RESOURCE_ELEMENTS;
    }
    return out;
}

size_t lte_decimate(const float *i_samples, const float *q_samples,
                    size_t pair_count, int factor, float *i_out, float *q_out,
                    size_t max) {
    /* A windowed sinc cut at half the new rate. What folds back from
       just past the edge lands just inside it: clear of an LTE cell in the
       middle, but on the edge of a 5G block at the furthest places a look
       covers. */
    float taps[8 * LTE_DECIMATE_MAX + 1];
    int half = 4 * factor, t;
    size_t n, count = factor > 0 ? pair_count / (size_t)factor : 0;
    double sum = 0.0;

    if (factor < 1 || factor > LTE_DECIMATE_MAX)
        return 0;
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
