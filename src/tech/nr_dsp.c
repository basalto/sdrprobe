#include "tech/nr_dsp.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "tech/lte_dsp.h"
#include "tech/lte_gold.h"

/*
 * The search runs in two stages.
 *
 * The primary sequence is looked for at every place in the period, at every
 * reference frequency asked about. That is done in the frequency domain: one
 * transform of the samples serves every reference frequency, and each takes
 * the quarter of its bins around itself, so what comes back is at a quarter of
 * the rate. Half a sequence length either side is thrown away between one
 * transform and the next, as any filtering by transform has to.
 *
 * The secondary sequence is then read only where the primary stood out, from
 * the samples themselves.
 */
#define BLOCK 2048
#define NARROW 512
#define SLOWER (BLOCK / NARROW)
#define HOP (BLOCK - NR_SYMBOL_SAMPLES)
#define HOP_NARROW (HOP / SLOWER)
#define PERIOD_NARROW (NR_PERIOD_SAMPLES / SLOWER)
#define BIN_HZ ((double)NR_SAMPLE_RATE_HZ / BLOCK)
/* Transform bins per subcarrier. */
#define BINS_PER_SUBCARRIER 4

/* The places looked at for each root: the strongest few, a symbol apart. Two
   cells of one operator can share a root and a frequency. */
#define PLACES 4
#define PLACE_GAP (NR_SYMBOL_SAMPLES / SLOWER)

static void m_sequence(int tap, const int *first, float *values) {
    int x[NR_SEQUENCE_LENGTH + 7];
    int i;

    memcpy(x, first, 7 * sizeof(*x));
    for (i = 0; i < NR_SEQUENCE_LENGTH; i++) {
        x[i + 7] = (x[i + tap] + x[i]) % 2;
        values[i] = 1.0f - 2.0f * (float)x[i];
    }
}

void nr_pss_sequence(int n_id_2, float *values) {
    static const int first[7] = { 0, 1, 1, 0, 1, 1, 1 };
    float x[NR_SEQUENCE_LENGTH];
    int n;

    m_sequence(4, first, x);
    for (n = 0; n < NR_SEQUENCE_LENGTH; n++)
        values[n] = x[(n + 43 * n_id_2) % NR_SEQUENCE_LENGTH];
}

void nr_sss_sequence(int n_id_1, int n_id_2, float *values) {
    static const int first[7] = { 1, 0, 0, 0, 0, 0, 0 };
    float x0[NR_SEQUENCE_LENGTH], x1[NR_SEQUENCE_LENGTH];
    int m0 = 15 * (n_id_1 / 112) + 5 * n_id_2;
    int m1 = n_id_1 % 112;
    int n;

    m_sequence(4, first, x0);
    m_sequence(1, first, x1);
    for (n = 0; n < NR_SEQUENCE_LENGTH; n++)
        values[n] = x0[(n + m0) % NR_SEQUENCE_LENGTH] *
                    x1[(n + m1) % NR_SEQUENCE_LENGTH];
}

/* The subcarrier, from the block's reference, that a sequence value is on:
   the 57th to the 183rd of 240, whose 121st is the reference. */
static int subcarrier_of(int n) {
    return n - 64;
}

static int wrap(int bin, int size) {
    return ((bin % size) + size) % size;
}

struct nr_search {
    struct lte_fft_plan wide, narrow, symbol;
    /* Each root's symbol in time, and its spectrum at the narrow rate,
       conjugated. */
    float time_re[3][NR_SYMBOL_SAMPLES], time_im[3][NR_SYMBOL_SAMPLES];
    float match_re[3][NARROW], match_im[3][NARROW];
    float pss[3][NR_SEQUENCE_LENGTH];
    float sss[3][336][NR_SEQUENCE_LENGTH];
    float *score[3];       /* by place in the period, one array a root */
};

static void search_free(struct nr_search *s) {
    if (!s)
        return;
    free(s->score[0]);
    free(s);
}

static struct nr_search *search_make(size_t references) {
    struct nr_search *s = calloc(1, sizeof(*s));
    int root, n;

    if (!s)
        return NULL;
    s->score[0] = malloc(references * 3 * PERIOD_NARROW * sizeof(float));
    if (!s->score[0]) {
        search_free(s);
        return NULL;
    }
    s->score[1] = s->score[0] + references * PERIOD_NARROW;
    s->score[2] = s->score[1] + references * PERIOD_NARROW;
    lte_fft_plan_make(&s->wide, BLOCK);
    lte_fft_plan_make(&s->narrow, NARROW);
    lte_fft_plan_make(&s->symbol, NR_SYMBOL_SAMPLES);
    for (root = 0; root < 3; root++) {
        float re[BLOCK] = { 0 }, im[BLOCK] = { 0 };
        double energy = 0.0;

        nr_pss_sequence(root, s->pss[root]);
        for (n = 0; n < 336; n++)
            nr_sss_sequence(n, root, s->sss[root][n]);
        for (n = 0; n < NR_SEQUENCE_LENGTH; n++)
            re[wrap(subcarrier_of(n), NR_SYMBOL_SAMPLES)] = s->pss[root][n];
        lte_fft_planned(&s->symbol, re, im, 1);
        for (n = 0; n < NR_SYMBOL_SAMPLES; n++) {
            s->time_re[root][n] = re[n];
            s->time_im[root][n] = im[n];
            energy += re[n] * re[n] + im[n] * im[n];
        }
        /* Unit energy, so that a correlation squared over the energy it was
           made from is a fraction. */
        for (n = 0; n < NR_SYMBOL_SAMPLES; n++) {
            re[n] /= (float)sqrt(energy);
            im[n] /= (float)sqrt(energy);
        }
        lte_fft_planned(&s->wide, re, im, 0);
        for (n = 0; n < NARROW; n++) {
            int bin = n < NARROW / 2 ? n : n - NARROW;

            s->match_re[root][n] = re[wrap(bin, BLOCK)];
            s->match_im[root][n] = -im[wrap(bin, BLOCK)];
        }
    }
    return s;
}

/*
 * Score every place in the period, for every root and reference: the fraction
 * of the energy under the sequence that is the sequence, averaged over the
 * periods. A fraction and not a level, so a burst of traffic a hundred times
 * as strong does not outrank a synchronisation block.
 */
static void score_places(struct nr_search *s, const float *i_samples,
                         const float *q_samples, int periods,
                         const double *reference_hz, int references) {
    static const int half_band = 64 * BINS_PER_SUBCARRIER;
    size_t total = (size_t)periods * NR_PERIOD_SAMPLES;
    size_t start;
    int r, root, n;

    memset(s->score[0], 0,
           (size_t)references * 3 * PERIOD_NARROW * sizeof(float));
    for (start = 0; start + BLOCK <= total; start += HOP) {
        float re[BLOCK], im[BLOCK];

        memcpy(re, i_samples + start, sizeof(re));
        memcpy(im, q_samples + start, sizeof(im));
        lte_fft_planned(&s->wide, re, im, 0);
        for (r = 0; r < references; r++) {
            int centre = (int)lround(reference_hz[r] / BIN_HZ);
            float band_re[NARROW], band_im[NARROW];
            float under[HOP_NARROW];
            double energy = 0.0;

            for (n = 0; n < NARROW; n++) {
                int bin = n < NARROW / 2 ? n : n - NARROW;
                int from = wrap(centre + bin, BLOCK);
                int keep = abs(bin) <= half_band;

                band_re[n] = keep ? re[from] : 0.0f;
                band_im[n] = keep ? im[from] : 0.0f;
            }
            {
                float y_re[NARROW], y_im[NARROW], power[NARROW];

                memcpy(y_re, band_re, sizeof(y_re));
                memcpy(y_im, band_im, sizeof(y_im));
                lte_fft_planned(&s->narrow, y_re, y_im, 1);
                for (n = 0; n < NARROW; n++)
                    power[n] = y_re[n] * y_re[n] + y_im[n] * y_im[n];
                for (n = 0; n < PLACE_GAP; n++)
                    energy += power[n];
                for (n = 0; n < HOP_NARROW; n++) {
                    under[n] = (float)energy;
                    energy += power[n + PLACE_GAP] - power[n];
                }
            }
            for (root = 0; root < 3; root++) {
                float *score = s->score[root] + (size_t)r * PERIOD_NARROW;
                float c_re[NARROW], c_im[NARROW];
                size_t place = start / SLOWER % PERIOD_NARROW;

                for (n = 0; n < NARROW; n++) {
                    c_re[n] = band_re[n] * s->match_re[root][n] -
                              band_im[n] * s->match_im[root][n];
                    c_im[n] = band_re[n] * s->match_im[root][n] +
                              band_im[n] * s->match_re[root][n];
                }
                lte_fft_planned(&s->narrow, c_re, c_im, 1);
                for (n = 0; n < HOP_NARROW; n++) {
                    if (under[n] > 0.0f)
                        score[place] += (c_re[n] * c_re[n] +
                                         c_im[n] * c_im[n]) /
                                        (under[n] * (float)SLOWER *
                                         (float)periods);
                    if (++place == PERIOD_NARROW)
                        place = 0;
                }
            }
        }
    }
}

void nr_take_out(const float *i_samples, const float *q_samples, size_t start,
                 size_t origin, double cycles_a_sample, float *re, float *im,
                 int count) {
    double step = -2.0 * M_PI * cycles_a_sample;
    int n;

    for (n = 0; n < count; n++) {
        size_t at = start + (size_t)n;
        double phase = step * (double)(at - origin);
        float c = (float)cos(phase), t = (float)sin(phase);
        float i = i_samples[at], q = q_samples[at];

        re[n] = i * c - q * t;
        im[n] = i * t + q * c;
    }
}

static void take_out(const float *i_samples, const float *q_samples,
                     size_t start, size_t origin, double hz,
                     float re[NR_SYMBOL_SAMPLES], float im[NR_SYMBOL_SAMPLES]) {
    nr_take_out(i_samples, q_samples, start, origin, hz / NR_SAMPLE_RATE_HZ,
                re, im, NR_SYMBOL_SAMPLES);
}

/* One symbol's 127 values. */
static void read_symbol(const struct nr_search *s, const float *i_samples,
                        const float *q_samples, size_t start, size_t origin,
                        double hz, float *re_out, float *im_out) {
    float re[NR_SYMBOL_SAMPLES], im[NR_SYMBOL_SAMPLES];
    int n;

    take_out(i_samples, q_samples, start, origin, hz, re, im);
    lte_fft_planned(&s->symbol, re, im, 0);
    for (n = 0; n < NR_SEQUENCE_LENGTH; n++) {
        int bin = wrap(subcarrier_of(n), NR_SYMBOL_SAMPLES);

        re_out[n] = re[bin];
        im_out[n] = im[bin];
    }
}

/* How far off `hz` the block is, from how much its phase turns between the two
   halves of the primary symbol. Good to 30 kHz either way. */
static double block_offset(const struct nr_search *s, const float *i_samples,
                           const float *q_samples, size_t place, int periods,
                           int root, double hz) {
    double turn_re = 0.0, turn_im = 0.0;
    int p, n;

    for (p = 0; p < periods; p++) {
        size_t start = place + (size_t)p * NR_PERIOD_SAMPLES;
        float x[NR_SYMBOL_SAMPLES], y[NR_SYMBOL_SAMPLES];
        double re[2] = { 0, 0 }, im[2] = { 0, 0 };

        take_out(i_samples, q_samples, start, start, hz, x, y);
        for (n = 0; n < NR_SYMBOL_SAMPLES; n++) {
            int half = n >= NR_SYMBOL_SAMPLES / 2;

            re[half] += x[n] * s->time_re[root][n] + y[n] * s->time_im[root][n];
            im[half] += y[n] * s->time_re[root][n] - x[n] * s->time_im[root][n];
        }
        turn_re += re[1] * re[0] + im[1] * im[0];
        turn_im += im[1] * re[0] - re[1] * im[0];
    }
    return atan2(turn_im, turn_re) /
           (2.0 * M_PI * (NR_SYMBOL_SAMPLES / 2) / NR_SAMPLE_RATE_HZ);
}

/* The channel at each subcarrier, from the primary symbol, smoothed over this
   many either side. */
#define SMOOTH 4

/* Read the secondary symbol of every period and score all 336 identities that
   share this root. */
static void read_identity(const struct nr_search *s, const float *i_samples,
                          const float *q_samples, size_t place, int periods,
                          int root, struct nr_cell *cell) {
    float score[336] = { 0 };
    double hz = cell->reference_hz + cell->offset_hz;
    int p, n, k, best = 0;

    for (p = 0; p < periods; p++) {
        size_t start = place + (size_t)p * NR_PERIOD_SAMPLES;
        float a_re[NR_SEQUENCE_LENGTH], a_im[NR_SEQUENCE_LENGTH];
        float b_re[NR_SEQUENCE_LENGTH], b_im[NR_SEQUENCE_LENGTH];
        float u_re[NR_SEQUENCE_LENGTH], u_im[NR_SEQUENCE_LENGTH];
        float energy = 0.0f;

        read_symbol(s, i_samples, q_samples, start, start, hz, a_re, a_im);
        read_symbol(s, i_samples, q_samples, start + NR_PSS_TO_SSS, start, hz,
                    b_re, b_im);
        for (n = 0; n < NR_SEQUENCE_LENGTH; n++) {
            a_re[n] *= s->pss[root][n];
            a_im[n] *= s->pss[root][n];
        }
        for (n = 0; n < NR_SEQUENCE_LENGTH; n++) {
            float h_re = 0.0f, h_im = 0.0f;

            for (k = n - SMOOTH; k <= n + SMOOTH; k++) {
                if (k < 0 || k >= NR_SEQUENCE_LENGTH)
                    continue;
                h_re += a_re[k];
                h_im += a_im[k];
            }
            u_re[n] = b_re[n] * h_re + b_im[n] * h_im;
            u_im[n] = b_im[n] * h_re - b_re[n] * h_im;
            energy += u_re[n] * u_re[n] + u_im[n] * u_im[n];
        }
        if (!(energy > 0.0f))
            continue;
        for (k = 0; k < 336; k++) {
            const float *d = s->sss[root][k];
            float re = 0.0f, im = 0.0f;

            for (n = 0; n < NR_SEQUENCE_LENGTH; n++) {
                re += u_re[n] * d[n];
                im += u_im[n] * d[n];
            }
            score[k] += (re * re + im * im) /
                        (energy * NR_SEQUENCE_LENGTH * (float)periods);
        }
    }
    for (k = 1; k < 336; k++)
        if (score[k] > score[best])
            best = k;
    cell->pci = 3 * best + root;
    cell->sss = score[best];
    cell->sss_next = 0.0f;
    for (k = 0; k < 336; k++)
        if (k != best && score[k] > cell->sss_next)
            cell->sss_next = score[k];
}

/*
 * How far the best identity must stand above the next, and it is not meant to
 * be enough alone. Measured over four periods and seven references a look,
 * 2026-12-30: chance passed 2.0 in 1 look of 25 at noise and in none of 74 on
 * air, reaching 2.23, while a cell too weak to see in one period read 2.3 to
 * 3.1. Chance named no identity twice in a row, so nr_scan.h asks again; a
 * factor that chance never passed would have lost that cell.
 */
#define NR_IDENTITY_FACTOR 2.0f

int nr_identity_stands(const struct nr_cell *cell) {
    return cell->sss > NR_IDENTITY_FACTOR * cell->sss_next;
}

/* Put one in the list, strongest first and each identity at one frequency
   once: a cell sends its block in several directions, each at its own time. */
static int keep_cell(struct nr_cell *out, int count, int max,
                     const struct nr_cell *cell) {
    int at, i;

    for (i = 0; i < count; i++)
        if (out[i].pci == cell->pci &&
            out[i].reference_hz == cell->reference_hz) {
            if (out[i].pss >= cell->pss)
                return count;
            memmove(out + i, out + i + 1,
                    (size_t)(count - i - 1) * sizeof(*out));
            count--;
            break;
        }
    for (at = 0; at < count && out[at].pss >= cell->pss; at++)
        ;
    if (at >= max)
        return count;
    if (count == max)
        count--;
    memmove(out + at + 1, out + at, (size_t)(count - at) * sizeof(*out));
    out[at] = *cell;
    return count + 1;
}

int nr_cell_search(const float *i_samples, const float *q_samples,
                   size_t pair_count, const double *reference_hz,
                   int reference_count, struct nr_cell *out, int max,
                   struct nr_cell *refused) {
    struct nr_search *s;
    int periods = (int)(pair_count / NR_PERIOD_SAMPLES);
    int r, root, tried, count = 0;

    if (refused)
        memset(refused, 0, sizeof(*refused));
    if (!i_samples || !q_samples || !out || max < 1 || periods < 1 ||
        reference_count < 1)
        return -1;
    if (periods > NR_MAX_PERIODS)
        periods = NR_MAX_PERIODS;
    s = search_make((size_t)reference_count);
    if (!s)
        return -1;
    score_places(s, i_samples, q_samples, periods, reference_hz,
                 reference_count);
    for (r = 0; r < reference_count; r++)
        for (root = 0; root < 3; root++) {
            float *score = s->score[root] + (size_t)r * PERIOD_NARROW;

            for (tried = 0; tried < PLACES; tried++) {
                struct nr_cell cell = { 0 };
                size_t place;
                int n, best = 0, within;

                for (n = 1; n < PERIOD_NARROW; n++)
                    if (score[n] > score[best])
                        best = n;
                place = (size_t)best * SLOWER;
                cell.pss = score[best];
                for (n = -PLACE_GAP; n <= PLACE_GAP; n++)
                    score[wrap(best + n, PERIOD_NARROW)] = 0.0f;
                /* The last period may not hold all of a block that begins
                   near its end. */
                within = periods;
                while (within > 0 &&
                       place + (size_t)(within - 1) * NR_PERIOD_SAMPLES +
                               NR_PSS_TO_SSS + NR_SYMBOL_SAMPLES > pair_count)
                    within--;
                if (!within)
                    continue;
                cell.reference_hz = reference_hz[r];
                cell.at_seconds = (double)place / NR_SAMPLE_RATE_HZ;
                cell.periods = within;
                cell.offset_hz = block_offset(s, i_samples, q_samples, place,
                                              within, root, reference_hz[r]);
                read_identity(s, i_samples, q_samples, place, within, root,
                              &cell);
                if (nr_identity_stands(&cell))
                    count = keep_cell(out, count, max, &cell);
                else if (refused && cell.sss * refused->sss_next >=
                                        refused->sss * cell.sss_next)
                    *refused = cell;
            }
        }
    search_free(s);
    return count;
}

/* ------------------------------------------------------------------ */
/* The broadcast channel around the synchronisation signals.           */
/* ------------------------------------------------------------------ */

#define BLOCK_SUBCARRIERS 240
#define BLOCK_SYMBOLS 4
#define SYMBOL_STEP (NR_PSS_TO_SSS / 2)
/* The demodulation reference signal: one subcarrier in four. */
#define DMRS_STEP 4
#define DMRS_COUNT 144
#define DMRS_A_SYMBOL (BLOCK_SUBCARRIERS / DMRS_STEP)
/* Begin a symbol this far into its prefix, so that a place found late by a few
   samples does not run into the next. */
#define EARLY 8

/* In the symbol of the secondary sequence the channel has only the 48
   subcarriers at either end. */
static int in_broadcast(int symbol, int k) {
    return symbol != 2 || k < 48 || k >= BLOCK_SUBCARRIERS - 48;
}

/* What it is for a cell and block index (38.211 section 7.4.1.4). */
static void dmrs_values(int pci, int block_index, float *re, float *im) {
    uint8_t c[2 * DMRS_COUNT];
    uint32_t seed = ((uint32_t)(block_index + 1) *
                     (uint32_t)(pci / 4 + 1) << 11) +
                    ((uint32_t)(block_index + 1) << 6) + (uint32_t)(pci % 4);
    int m;

    lte_gold_sequence(seed, 2 * DMRS_COUNT, c);
    for (m = 0; m < DMRS_COUNT; m++) {
        re[m] = (1.0f - 2.0f * c[2 * m]) * (float)M_SQRT1_2;
        im[m] = (1.0f - 2.0f * c[2 * m + 1]) * (float)M_SQRT1_2;
    }
}

/* Subcarriers either side that a channel estimate is made from. */
#define CHANNEL_REACH 14

/* The block's subcarriers, by symbol. The first symbol has no broadcast. */
struct grid {
    float re[BLOCK_SYMBOLS][BLOCK_SUBCARRIERS];
    float im[BLOCK_SYMBOLS][BLOCK_SUBCARRIERS];
};

/* The channel at each reference signal, which is what is left when the signal
   is taken out. Zero where the symbol has none. */
struct heard {
    float re[BLOCK_SYMBOLS][DMRS_A_SYMBOL];
    float im[BLOCK_SYMBOLS][DMRS_A_SYMBOL];
};

static void read_grid(const float *i_samples, const float *q_samples,
                      size_t start, double hz, struct grid *g) {
    struct lte_fft_plan plan;
    int symbol, k;

    lte_fft_plan_make(&plan, NR_SYMBOL_SAMPLES);
    for (symbol = 1; symbol < BLOCK_SYMBOLS; symbol++) {
        float x[NR_SYMBOL_SAMPLES], y[NR_SYMBOL_SAMPLES];

        take_out(i_samples, q_samples, start + (size_t)symbol * SYMBOL_STEP,
                 start, hz, x, y);
        lte_fft_planned(&plan, x, y, 0);
        for (k = 0; k < BLOCK_SUBCARRIERS; k++) {
            int bin = wrap(k - BLOCK_SUBCARRIERS / 2, NR_SYMBOL_SAMPLES);

            g->re[symbol][k] = x[bin];
            g->im[symbol][k] = y[bin];
        }
    }
}

static void hear_dmrs(const struct grid *g, int pci, int block_index,
                      struct heard *h) {
    float re[DMRS_COUNT], im[DMRS_COUNT];
    int symbol, j, m = 0;

    memset(h, 0, sizeof(*h));
    dmrs_values(pci, block_index, re, im);
    for (symbol = 1; symbol < BLOCK_SYMBOLS; symbol++)
        for (j = 0; j < DMRS_A_SYMBOL; j++) {
            int k = pci % DMRS_STEP + j * DMRS_STEP;
            float a = g->re[symbol][k], b = g->im[symbol][k];

            if (!in_broadcast(symbol, k))
                continue;
            h->re[symbol][j] = a * re[m] + b * im[m];
            h->im[symbol][j] = b * re[m] - a * im[m];
            m++;
        }
}

/*
 * Which of the eight blocks it is. Heard with the right reference signal the
 * channel is nearly the same four subcarriers on; with a wrong one it is
 * noise. How it turns from one to the next is the delay, into `slope`.
 */
static int block_index_of(const struct grid *g, int pci, double *slope,
                          float *fit) {
    int index, best = 0;

    *fit = -1.0f;
    for (index = 0; index < NR_MIB_BLOCKS; index++) {
        double sum_re = 0.0, sum_im = 0.0, energy = 0.0;
        struct heard h;
        float alike;
        int symbol, j;

        hear_dmrs(g, pci, index, &h);
        for (symbol = 1; symbol < BLOCK_SYMBOLS; symbol++)
            for (j = 0; j < DMRS_A_SYMBOL; j++) {
                float a = h.re[symbol][j], b = h.im[symbol][j];

                energy += a * a + b * b;
                if (!j)
                    continue;
                sum_re += a * h.re[symbol][j - 1] + b * h.im[symbol][j - 1];
                sum_im += b * h.re[symbol][j - 1] - a * h.im[symbol][j - 1];
            }
        alike = energy > 0.0 ? (float)(hypot(sum_re, sum_im) / energy) : 0.0f;
        if (alike > *fit) {
            *fit = alike;
            best = index;
            *slope = atan2(sum_im, sum_re) / DMRS_STEP;
        }
    }
    return best;
}

/* The channel at subcarrier `k`, from the reference signals within reach. */
static void channel_at(const struct heard *h, int symbol, int first, int k,
                       float *re, float *im) {
    int j;

    *re = *im = 0.0f;
    for (j = 0; j < DMRS_A_SYMBOL; j++)
        if (abs(first + j * DMRS_STEP - k) <= CHANNEL_REACH) {
            *re += h->re[symbol][j];
            *im += h->im[symbol][j];
        }
}

int nr_broadcast_soft(const float *i_samples, const float *q_samples,
                      size_t pair_count, const struct nr_cell *cell,
                      int period, float soft[NR_MIB_SOFT_BITS], float *fit) {
    size_t start = (size_t)lround(cell->at_seconds * NR_SAMPLE_RATE_HZ) +
                   (size_t)period * NR_PERIOD_SAMPLES;
    int first = cell->pci % DMRS_STEP;
    int symbol, k, index, out = 0;
    double slope = 0.0;
    float alike;
    struct grid g;
    struct heard h;

    if (fit)
        *fit = 0.0f;
    if (start < EARLY ||
        start + 3 * SYMBOL_STEP + NR_SYMBOL_SAMPLES > pair_count)
        return -1;
    read_grid(i_samples, q_samples, start - EARLY,
              cell->reference_hz + cell->offset_hz, &g);
    index = block_index_of(&g, cell->pci, &slope, &alike);
    if (fit)
        *fit = alike;
    for (symbol = 1; symbol < BLOCK_SYMBOLS; symbol++)
        for (k = 0; k < BLOCK_SUBCARRIERS; k++) {
            float c = (float)cos(-slope * k), t = (float)sin(-slope * k);
            float a = g.re[symbol][k], b = g.im[symbol][k];

            g.re[symbol][k] = a * c - b * t;
            g.im[symbol][k] = a * t + b * c;
        }
    hear_dmrs(&g, cell->pci, index, &h);
    for (symbol = 1; symbol < BLOCK_SYMBOLS; symbol++)
        for (k = 0; k < BLOCK_SUBCARRIERS; k++) {
            float re, im;

            if (!in_broadcast(symbol, k) || k % DMRS_STEP == first)
                continue;
            channel_at(&h, symbol, first, k, &re, &im);
            soft[out++] = g.re[symbol][k] * re + g.im[symbol][k] * im;
            soft[out++] = g.im[symbol][k] * re - g.re[symbol][k] * im;
        }
    return index;
}

int nr_broadcast_read(const float *i_samples, const float *q_samples,
                      size_t pair_count, struct nr_cell *cell) {
    int period;

    cell->reads = 0;
    for (period = 0; period < cell->periods; period++) {
        float soft[NR_MIB_SOFT_BITS];
        int index = nr_broadcast_soft(i_samples, q_samples, pair_count, cell,
                                      period, soft, NULL);

        if (index >= 0 && nr_mib_decode(soft, cell->pci, index, &cell->mib)) {
            cell->reads++;
            cell->mib_period = period;
        }
    }
    return cell->reads;
}
