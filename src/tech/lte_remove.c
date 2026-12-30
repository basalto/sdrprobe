#include "tech/lte_remove.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "tech/lte_diversity.h"
#include "tech/lte_session.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define WIDTH LTE_PBCH_SUBCARRIERS
#define SYNC_FROM ((WIDTH - LTE_SYNC_SUBCARRIERS) / 2)
/* Slot 1 as far as the last symbol the search and the readers use. */
#define SLOT1_SYMBOLS 5

/* The samples a cell is taken out of, and how far off its frequency is. */
struct air {
    float *i, *q;
    long count;
    double step;            /* radians a sample */
};

/* The central 72 subcarriers of one symbol, or how they arrived. */
struct row {
    float re[WIDTH], im[WIDTH];
};

/* ------------------------------------------------------------------ */
/* One symbol, out of the samples and back.                            */
/* ------------------------------------------------------------------ */

static int bin_of(int index) {
    return lte_subcarrier_bin(index < WIDTH / 2 ? index - WIDTH / 2
                                                : index - WIDTH / 2 + 1);
}

static void read_row(const struct air *air, long at, struct row *out) {
    float re[LTE_FFT_SIZE], im[LTE_FFT_SIZE];
    int n;

    for (n = 0; n < LTE_FFT_SIZE; n++) {
        double phase = -air->step * (double)(at + n);
        float c = (float)cos(phase), s = (float)sin(phase);

        re[n] = air->i[at + n] * c - air->q[at + n] * s;
        im[n] = air->i[at + n] * s + air->q[at + n] * c;
    }
    lte_fft(re, im, LTE_FFT_SIZE, 0);
    for (n = 0; n < WIDTH; n++) {
        out->re[n] = re[bin_of(n)];
        out->im[n] = im[bin_of(n)];
    }
}

/* Take a symbol out, its cyclic prefix of `prefix` samples with it. */
static void subtract_row(struct air *air, long at, int prefix,
                         const struct row *row) {
    float re[LTE_FFT_SIZE] = {0}, im[LTE_FFT_SIZE] = {0};
    int n;

    for (n = 0; n < WIDTH; n++) {
        re[bin_of(n)] = row->re[n];
        im[bin_of(n)] = row->im[n];
    }
    lte_fft(re, im, LTE_FFT_SIZE, 1);
    for (n = -prefix; n < LTE_FFT_SIZE; n++) {
        double phase = air->step * (double)(at + n);
        float c = (float)cos(phase), s = (float)sin(phase);
        int from = (n + LTE_FFT_SIZE) % LTE_FFT_SIZE;

        if (at + n < 0 || at + n >= air->count)
            continue;
        air->i[at + n] -= re[from] * c - im[from] * s;
        air->q[at + n] -= re[from] * s + im[from] * c;
    }
}

/*
 * How the cell arrived on every subcarrier, from where that is known: `count`
 * places, `spacing` apart from `first`. An average weighted by a Gaussian of
 * eight subcarriers, about the mean delay, so that a delay's slope is kept.
 */
#define SMOOTHING 8.0
static void smooth(const float *re, const float *im, int count, int first,
                   int spacing, struct row *out) {
    float weight[WIDTH], flat_re[WIDTH], flat_im[WIDTH];
    double sum_re = 0.0, sum_im = 0.0, slope;
    int k, n;

    for (n = 1; n < count; n++) {
        sum_re += re[n] * re[n - 1] + im[n] * im[n - 1];
        sum_im += im[n] * re[n - 1] - re[n] * im[n - 1];
    }
    slope = atan2(sum_im, sum_re) / spacing;
    for (n = 0; n < count; n++) {
        float c = (float)cos(slope * spacing * n);
        float s = (float)-sin(slope * spacing * n);

        flat_re[n] = re[n] * c - im[n] * s;
        flat_im[n] = re[n] * s + im[n] * c;
    }
    for (k = 0; k < WIDTH; k++)
        weight[k] = (float)exp(-0.5 * k * k / (SMOOTHING * SMOOTHING));
    for (k = 0; k < WIDTH; k++) {
        float c = (float)cos(slope * (k - first));
        float s = (float)sin(slope * (k - first));
        float total = 0.0f, sr = 0.0f, si = 0.0f;

        for (n = 0; n < count; n++) {
            float w = weight[abs(k - first - spacing * n)];

            sr += w * flat_re[n];
            si += w * flat_im[n];
            total += w;
        }
        sr /= total;
        si /= total;
        out->re[k] = sr * c - si * s;
        out->im[k] = sr * s + si * c;
    }
}

/* ------------------------------------------------------------------ */
/* What the cell sends.                                                */
/* ------------------------------------------------------------------ */

/*
 * The two synchronisation signals of one half-frame. How they arrived comes
 * from the secondary one, which is this cell's alone: the primary one may be
 * another cell's as well, and then it measures the two together.
 */
static void remove_sync(struct air *air, long half_frame, int subframe5,
                        const struct lte_cell *cell) {
    float s[LTE_SYNC_SUBCARRIERS], pr[LTE_SYNC_SUBCARRIERS];
    float pi[LTE_SYNC_SUBCARRIERS], hr[LTE_SYNC_SUBCARRIERS];
    float hi[LTE_SYNC_SUBCARRIERS];
    struct row seen, channel, primary, secondary;
    long at = half_frame + LTE_PSS_USEFUL_OFFSET;
    int n;

    if (at < LTE_SSS_LEAD_NORMAL || at + LTE_FFT_SIZE > air->count)
        return;
    lte_sss_sequence(cell->n_id_1, cell->n_id_2, subframe5, s);
    lte_pss_sequence(cell->n_id_2, pr, pi);
    read_row(air, at - LTE_SSS_LEAD_NORMAL, &seen);
    for (n = 0; n < LTE_SYNC_SUBCARRIERS; n++) {
        hr[n] = seen.re[SYNC_FROM + n] * s[n];
        hi[n] = seen.im[SYNC_FROM + n] * s[n];
    }
    smooth(hr, hi, LTE_SYNC_SUBCARRIERS, SYNC_FROM, 1, &channel);
    memset(&primary, 0, sizeof(primary));
    memset(&secondary, 0, sizeof(secondary));
    for (n = 0; n < LTE_SYNC_SUBCARRIERS; n++) {
        int k = SYNC_FROM + n;

        secondary.re[k] = channel.re[k] * s[n];
        secondary.im[k] = channel.im[k] * s[n];
        primary.re[k] = channel.re[k] * pr[n] - channel.im[k] * pi[n];
        primary.im[k] = channel.re[k] * pi[n] + channel.im[k] * pr[n];
    }
    subtract_row(air, at - LTE_SSS_LEAD_NORMAL, LTE_CP_REST_SAMPLES,
                 &secondary);
    subtract_row(air, at, LTE_CP_REST_SAMPLES, &primary);
}

/* The broadcast channel's four symbols as they would arrive, in the order the
   standard fills them. */
static void send_broadcast(const float bits[LTE_PBCH_SOFT_BITS], int ports,
                           int pci, const struct row channel[LTE_PORT_COUNT],
                           struct row sent[SLOT1_SYMBOLS]) {
    int place[LTE_PBCH_RESOURCE_ELEMENTS], count = 0, symbol, k, n;

    for (symbol = 0; symbol < LTE_PBCH_SYMBOLS; symbol++)
        for (k = 0; k < WIDTH; k++)
            if (symbol >= 2 || k % 3 != pci % 3)
                place[count++] = symbol * WIDTH + k;
    for (n = 0; n + 1 < count; n += 2) {
        struct row *row = &sent[place[n] / WIDTH];
        int a = place[n] % WIDTH, b = place[n + 1] % WIDTH, i;
        int p = ports == 4 ? (n / 2) & 1 : 0, q = ports == 4 ? p + 2 : 1;
        float h0[2], h1[2] = {0.0f, 0.0f}, x[4], out[4];

        for (i = 0; i < 4; i++)
            x[i] = bits[2 * n + i];
        h0[0] = 0.5f * (channel[p].re[a] + channel[p].re[b]);
        h0[1] = 0.5f * (channel[p].im[a] + channel[p].im[b]);
        if (ports > 1) {
            h1[0] = 0.5f * (channel[q].re[a] + channel[q].re[b]);
            h1[1] = 0.5f * (channel[q].im[a] + channel[q].im[b]);
        }
        lte_pair_sent(h0, h1, x, out);
        row->re[a] = out[0];
        row->im[a] = out[1];
        row->re[b] = out[2];
        row->im[b] = out[3];
    }
}

/* Give a row the size and the turn that fit what was seen best: the channel
   was measured in another symbol, and the bits have no size of their own. */
static void fit_row(struct row *sent, const struct row *seen) {
    double re = 0.0, im = 0.0, energy = 0.0;
    int k;

    for (k = 0; k < WIDTH; k++) {
        re += sent->re[k] * seen->re[k] + sent->im[k] * seen->im[k];
        im += sent->re[k] * seen->im[k] - sent->im[k] * seen->re[k];
        energy += sent->re[k] * sent->re[k] + sent->im[k] * sent->im[k];
    }
    if (!(energy > 0.0))
        return;
    re /= energy;
    im /= energy;
    for (k = 0; k < WIDTH; k++) {
        float was = sent->re[k];

        sent->re[k] = (float)(was * re - sent->im[k] * im);
        sent->im[k] = (float)(was * im + sent->im[k] * re);
    }
}

/* Slot 1 of a frame: the broadcast channel, and the reference signals up to
   the second symbol that has them. */
static void remove_broadcast(struct air *air, long frame,
                             const struct lte_cell *cell,
                             const struct lte_mib *mib) {
    struct row seen[SLOT1_SYMBOLS], sent[SLOT1_SYMBOLS];
    struct row channel[SLOT1_SYMBOLS][LTE_PORT_COUNT], first[LTE_PORT_COUNT];
    float bits[LTE_PBCH_SOFT_BITS];
    long at[SLOT1_SYMBOLS];
    int symbol, port, n;

    lte_mib_encode(mib, cell->pci, mib->system_frame_number % LTE_MIB_QUARTERS,
                   bits);
    memset(sent, 0, sizeof(sent));
    memset(first, 0, sizeof(first));
    for (symbol = 0; symbol < SLOT1_SYMBOLS; symbol++) {
        at[symbol] = frame + LTE_SLOT_SAMPLES + LTE_CP_FIRST_SAMPLES +
                     symbol * (LTE_FFT_SIZE + LTE_CP_REST_SAMPLES);
        read_row(air, at[symbol], &seen[symbol]);
    }
    for (symbol = 0; symbol < SLOT1_SYMBOLS; symbol++)
        for (port = 0; port < mib->antenna_ports; port++) {
            float pr[WIDTH / 6], pi[WIDTH / 6], hr[WIDTH / 6], hi[WIDTH / 6];
            int places[WIDTH / 6];
            int count = lte_crs_subcarriers(cell->pci, 1, symbol, port,
                                            places);

            if (count <= 0)
                continue;
            lte_crs_sequence(cell->pci, 1, symbol, port, 0, pr, pi);
            for (n = 0; n < count; n++) {
                float re = seen[symbol].re[places[n]];
                float im = seen[symbol].im[places[n]];

                hr[n] = re * pr[n] + im * pi[n];
                hi[n] = im * pr[n] - re * pi[n];
            }
            smooth(hr, hi, count, places[0], 6, &channel[symbol][port]);
            if (symbol < LTE_PBCH_SYMBOLS)
                first[port] = channel[symbol][port];
        }
    send_broadcast(bits, mib->antenna_ports, cell->pci, first, sent);
    for (symbol = 0; symbol < LTE_PBCH_SYMBOLS; symbol++)
        fit_row(&sent[symbol], &seen[symbol]);
    /* The references last: they are measured where they are, and need no fit. */
    for (symbol = 0; symbol < SLOT1_SYMBOLS; symbol++) {
        for (port = 0; port < mib->antenna_ports; port++) {
            const struct row *h = &channel[symbol][port];
            float pr[WIDTH / 6], pi[WIDTH / 6];
            int places[WIDTH / 6];
            int count = lte_crs_subcarriers(cell->pci, 1, symbol, port,
                                            places);

            if (count <= 0)
                continue;
            lte_crs_sequence(cell->pci, 1, symbol, port, 0, pr, pi);
            for (n = 0; n < count; n++) {
                int k = places[n];

                sent[symbol].re[k] = h->re[k] * pr[n] - h->im[k] * pi[n];
                sent[symbol].im[k] = h->re[k] * pi[n] + h->im[k] * pr[n];
            }
        }
        subtract_row(air, at[symbol],
                     symbol ? LTE_CP_REST_SAMPLES : LTE_CP_FIRST_SAMPLES,
                     &sent[symbol]);
    }
}

int lte_cell_remove(float *i_samples, float *q_samples, size_t pair_count,
                    double sample_rate, const struct lte_cell *cell,
                    const struct lte_mib *mib) {
    struct air air;
    long frame;
    int back = 0;

    if (!i_samples || !q_samples || !cell || !mib || cell->extended_cp ||
        fabs(sample_rate - LTE_SAMPLE_RATE_HZ) > 1.0)
        return -1;
    air.i = i_samples;
    air.q = q_samples;
    air.count = (long)pair_count;
    air.step = 2.0 * M_PI * cell->frequency_offset_hz / sample_rate;
    for (frame = (long)cell->subframe0_start; frame > 0;
         frame -= LTE_FRAME_SAMPLES)
        back++;
    for (; frame < air.count; frame += LTE_FRAME_SAMPLES, back--) {
        remove_sync(&air, frame, 0, cell);
        remove_sync(&air, frame + LTE_HALF_FRAME_SAMPLES, 1, cell);
        if (frame >= 0 && frame + LTE_SUBFRAME_SAMPLES <= air.count) {
            struct lte_mib then = *mib;

            then.system_frame_number =
                (mib->system_frame_number - back + 1024) % 1024;
            remove_broadcast(&air, frame, cell, &then);
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* And what was under it.                                              */
/* ------------------------------------------------------------------ */

static double energy_of(const float *i, const float *q, size_t at) {
    double energy = 0.0;
    size_t n;

    for (n = at; n < at + LTE_FFT_SIZE; n++)
        energy += (double)i[n] * i[n] + (double)q[n] * q[n];
    return energy;
}

/* How much of the block's energy in a symbol is still there. */
static float share_left(const float *i_samples, const float *q_samples,
                        const struct lte_remainder *left, size_t at) {
    double whole = energy_of(i_samples, q_samples, at);
    double rest = energy_of(left->i, left->q, at);

    return whole > rest ? (float)(rest / whole) : 1.0f;
}

int lte_cells_read(const float *i_samples, const float *q_samples,
                   size_t pair_count, double sample_rate, float full_scale,
                   struct lte_remainder *under,
                   struct lte_cell_read out[LTE_CELLS_READ_MAX]) {
    struct lte_cell cells[LTE_MAX_CELLS_PER_CARRIER];
    int found, count, i, k, taken = 0;

    found = count = lte_cell_search_all(i_samples, q_samples, pair_count,
                                        sample_rate, full_scale, cells,
                                        LTE_MAX_CELLS_PER_CARRIER, NULL);
    for (i = 0; i < found; i++) {
        out[i].cell = cells[i];
        out[i].read = lte_broadcast_read(i_samples, q_samples, pair_count,
                                         sample_rate, &cells[i], &out[i].mib,
                                         NULL, NULL);
    }
    if (!under || pair_count > LTE_REMAINDER_PAIRS)
        return count;
    memcpy(under->i, i_samples, pair_count * sizeof(under->i[0]));
    memcpy(under->q, q_samples, pair_count * sizeof(under->q[0]));
    for (i = 0; i < found; i++)
        taken += out[i].read &&
                 lte_cell_remove(under->i, under->q, pair_count, sample_rate,
                                 &out[i].cell, &out[i].mib) == 0;
    if (!taken)
        return count;

    found = lte_cell_search_all(under->i, under->q, pair_count, sample_rate,
                                full_scale, cells, LTE_MAX_CELLS_PER_CARRIER,
                                NULL);
    for (i = 0; i < found; i++) {
        struct lte_cell_read *entry;
        struct lte_mib mib;
        size_t primary = cells[i].subframe0_start + LTE_PSS_USEFUL_OFFSET;
        float left;

        for (k = 0; k < count && out[k].cell.pci != cells[i].pci; k++)
            ;
        if ((k < count && out[k].read) ||
            !lte_broadcast_read(under->i, under->q, pair_count, sample_rate,
                                &cells[i], &mib, NULL, NULL))
            continue;
        entry = &out[k];
        entry->cell = cells[i];
        entry->mib = mib;
        entry->read = 1;
        left = share_left(i_samples, q_samples, under, primary);
        entry->cell.pss_correlation *= sqrtf(left);
        entry->cell.pss_runner_up *= sqrtf(left);
        left = share_left(i_samples, q_samples, under,
                          primary - LTE_SSS_LEAD_NORMAL);
        entry->cell.sss_correlation *= left;
        entry->cell.sss_runner_up *= left;
        count += k == count;
    }
    return count;
}
