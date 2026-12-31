#include "tech/nr_sib1.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "tech/lte_dsp.h"
#include "tech/nr_shared.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* At the wide rate, which is the same number of samples to a frame at either
   spacing. */
#define FRAME (NR_WIDE_RATE_HZ / 100)
#define SYMBOL_MAX 2048
/* More of a prefix on the first symbol of every half millisecond. */
#define LONGER 16

struct grid {
    double subcarrier_hz;
    int symbol, prefix;        /* samples */
    int early;                 /* begin a symbol this far into its prefix, as
                                  the broadcast channel does */
    int half_ms_symbols;
    long slot;
};

static struct grid grid_of(int spacing_khz) {
    struct grid g;

    g.subcarrier_hz = 1e3 * spacing_khz;
    g.symbol = NR_WIDE_RATE_HZ / (1000 * spacing_khz);
    g.prefix = g.symbol * 9 / 128;
    g.early = g.symbol / 64;
    g.half_ms_symbols = 7 * spacing_khz / 15;
    g.slot = FRAME / nr_frame_slots(spacing_khz);
    return g;
}

#define SUBCARRIERS (NR_CONTROL_BLOCKS_MAX * NR_BLOCK_SUBCARRIERS)
/* A reference signal on subcarriers 1, 5 and 9 of each block. */
#define DMRS_STEP 4
#define DMRS_FIRST 1
#define DMRS_BLOCK 3
/* A cell in these bands sends in up to eight directions. */
#define DIRECTIONS_MAX 8
/* Subcarriers either side that a channel estimate is made from. */
#define CHANNEL_REACH 14

/* Where symbol `l` of a slot begins, past its prefix. */
static size_t symbol_at(const struct grid *g, int l) {
    return (size_t)(g->prefix + LONGER * (1 + l / g->half_ms_symbols)) +
           (size_t)l * (size_t)(g->symbol + g->prefix);
}

/* The first sample of the frame that the block read was in, which may be
   before the samples begin. */
static long frame_at(const struct grid *g, const struct nr_cell *cell) {
    /* Two blocks to a slot, from its third symbol and its ninth: cases A and C
       of 38.213 section 4.1. */
    int index = cell->mib.block_index;
    long half = cell->mib.second_half ? FRAME / 2 : 0;
    int symbol = index % 2 ? 8 : 2;

    return lround(cell->at_seconds * NR_WIDE_RATE_HZ) +
           (long)cell->mib_period * 2 * FRAME - half - index / 2 * g->slot -
           (long)symbol_at(g, symbol);
}

struct symbol {
    float re[SUBCARRIERS], im[SUBCARRIERS];
    /* The channel at each reference signal. */
    float h_re[DMRS_BLOCK * NR_CONTROL_BLOCKS_MAX];
    float h_im[DMRS_BLOCK * NR_CONTROL_BLOCKS_MAX];
};

/* One symbol's subcarriers, `width` of them about `hz` from the tuned
   centre. */
static void read_subcarriers(const struct grid *g, const float *i_samples,
                             const float *q_samples, size_t start,
                             double hz, int width, float *re, float *im) {
    float x[SYMBOL_MAX], y[SYMBOL_MAX];
    int k;

    nr_take_out(i_samples, q_samples, start - (size_t)g->early,
                start - (size_t)g->early, hz / NR_WIDE_RATE_HZ, x, y,
                g->symbol);
    lte_fft(x, y, g->symbol, 0);
    for (k = 0; k < width; k++) {
        int bin = (k - width / 2 + g->symbol) % g->symbol;

        re[k] = x[bin];
        im[k] = y[bin];
    }
}

/* `hz` is the middle of the set, from the tuned centre. */
static void read_symbol(const struct grid *g, const float *i_samples,
                        const float *q_samples, size_t start, double hz,
                        const struct nr_control_set *set, int pci, int slot,
                        int l, struct symbol *s) {
    float p_re[DMRS_BLOCK * NR_CONTROL_BLOCKS_MAX];
    float p_im[DMRS_BLOCK * NR_CONTROL_BLOCKS_MAX];
    int k, n;

    read_subcarriers(g, i_samples, q_samples, start, hz,
                     set->blocks * NR_BLOCK_SUBCARRIERS, s->re, s->im);
    nr_control_dmrs(set, pci, slot, l, p_re, p_im);
    for (n = 0; n < DMRS_BLOCK * set->blocks; n++) {
        k = DMRS_FIRST + n * DMRS_STEP;
        s->h_re[n] = s->re[k] * p_re[n] + s->im[k] * p_im[n];
        s->h_im[n] = s->im[k] * p_re[n] - s->re[k] * p_im[n];
    }
}

/* What one symbol counts for beside the others: one over its own level in the
   blocks in use. Another transmission may be on one of them and not the rest,
   and at 760.95 MHz one 90 times as strong as the cell is; added up as they
   come, it was all that was left of the message. */
static float symbol_weight(const struct symbol *s, const uint8_t *in_use,
                           int blocks) {
    double power = 0.0;
    int k, count = 0;

    for (k = 0; k < NR_BLOCK_SUBCARRIERS * blocks; k++)
        if (in_use[k / NR_BLOCK_SUBCARRIERS]) {
            power += s->re[k] * s->re[k] + s->im[k] * s->im[k];
            count++;
        }
    return power > 0.0 ? (float)(count / power) : 0.0f;
}

/*
 * One candidate's soft bits, and how much its reference signals look like
 * themselves. The channel is taken to be one channel only within a run of
 * blocks sent together, since each run may be sent in its own direction.
 */
static float read_candidate(const struct symbol *symbols,
                            const struct nr_control_set *set, int pci,
                            const struct nr_control_candidate *candidate,
                            float *soft) {
    uint8_t in_use[NR_CONTROL_BLOCKS_MAX];
    float weight[NR_CONTROL_SYMBOLS_MAX];
    /* Reference signals in a run. */
    int run = NR_ELEMENT_BLOCKS / set->symbols * DMRS_BLOCK;
    double sum_re = 0.0, sum_im = 0.0, energy = 0.0, slope;
    int l, n, k, j, out = 0;

    nr_control_blocks(set, pci, candidate, in_use);
    for (l = 0; l < set->symbols; l++)
        weight[l] = symbol_weight(&symbols[l], in_use, set->blocks);
    for (l = 0; l < set->symbols; l++)
        for (n = 0; n < DMRS_BLOCK * set->blocks; n++) {
            const struct symbol *s = &symbols[l];
            float a = s->h_re[n], b = s->h_im[n];

            if (!in_use[n / DMRS_BLOCK])
                continue;
            if (n % run == 0)
                continue;
            energy += 0.5 * weight[l] *
                      (a * a + b * b + s->h_re[n - 1] * s->h_re[n - 1] +
                       s->h_im[n - 1] * s->h_im[n - 1]);
            sum_re += weight[l] * (a * s->h_re[n - 1] + b * s->h_im[n - 1]);
            sum_im += weight[l] * (b * s->h_re[n - 1] - a * s->h_im[n - 1]);
        }
    /* How the channel turns from one subcarrier to the next is the delay. */
    slope = atan2(sum_im, sum_re) / DMRS_STEP;
    for (l = 0; l < set->symbols; l++)
        for (k = 0; k < NR_BLOCK_SUBCARRIERS * set->blocks; k++) {
            const struct symbol *s = &symbols[l];
            float re = 0.0f, im = 0.0f;
            int first = k / (run * DMRS_STEP) * run;

            if (!in_use[k / NR_BLOCK_SUBCARRIERS] ||
                k % DMRS_STEP == DMRS_FIRST)
                continue;
            for (n = first; n < first + run; n++) {
                float c, t;

                j = DMRS_FIRST + n * DMRS_STEP - k;
                if (j < -CHANNEL_REACH || j > CHANNEL_REACH)
                    continue;
                c = (float)cos(-slope * j);
                t = (float)sin(-slope * j);
                re += s->h_re[n] * c - s->h_im[n] * t;
                im += s->h_re[n] * t + s->h_im[n] * c;
            }
            soft[out++] = weight[l] * (s->re[k] * re + s->im[k] * im);
            soft[out++] = weight[l] * (s->im[k] * re - s->re[k] * im);
        }
    return energy > 0.0 ? (float)(hypot(sum_re, sum_im) / energy) : 0.0f;
}

static void look_at(const struct grid *g, const float *i_samples,
                    const float *q_samples, const struct nr_control_set *set,
                    int pci, double hz, struct nr_control_look *look) {
    struct symbol symbols[NR_CONTROL_SYMBOLS_MAX];
    struct nr_control_candidate candidates[NR_CONTROL_CANDIDATES_MAX];
    int count = nr_control_candidates(set, candidates), l, k;

    for (l = 0; l < set->symbols; l++)
        read_symbol(g, i_samples, q_samples,
                    look->at + symbol_at(g, look->symbol + l), hz, set, pci,
                    look->slot, look->symbol + l, &symbols[l]);
    for (k = 0; k < count && !look->read; k++) {
        float soft[NR_CONTROL_SOFT_MAX];
        float fit = read_candidate(symbols, set, pci, &candidates[k], soft);

        if (nr_assignment_decode(soft, set, pci, &candidates[k],
                                 &look->assignment)) {
            look->read = 1;
            look->fit = 0.0f;
        }
        if (fit > look->fit) {
            look->fit = fit;
            look->candidate = candidates[k];
        }
    }
}

struct occasion {
    int slot;                  /* from the start of an even frame */
    int symbol;
};

/* A cell sends the message once in each direction it transmits in, and which
   of them was read says nothing about which is heard here. So this is every
   one of them, in order of time and each once. Returns how many. */
static int occasions(const struct nr_control_set *set, int search_space,
                     struct occasion out[2 * DIRECTIONS_MAX]) {
    int slots = nr_frame_slots(set->spacing_khz);
    int count = 0, k, n;

    /* Each may be in the slot named or the one after it. */
    for (k = 0; k < 2 * nr_block_count(set->spacing_khz); k++) {
        struct nr_control_time when;
        struct occasion o;

        if (nr_control_time_from(search_space, k / 2, set, &when) < 0)
            return 0;
        o.slot = when.slot + when.odd_frame * slots + k % 2;
        o.symbol = when.symbol;
        for (n = count; n > 0 && (out[n - 1].slot > o.slot ||
                                  (out[n - 1].slot == o.slot &&
                                   out[n - 1].symbol > o.symbol)); n--)
            ;
        if (n > 0 && out[n - 1].slot == o.slot &&
            out[n - 1].symbol == o.symbol)
            continue;
        memmove(&out[n + 1], &out[n], (size_t)(count - n) * sizeof(*out));
        out[n] = o;
        count++;
    }
    return count;
}

/* The middle of the control resource set, from the tuned centre. */
static double middle_of(const struct nr_cell *cell,
                        const struct nr_control_set *set) {
    double subcarrier = 1e3 * set->spacing_khz;

    /* The offset is counted in subcarriers of 15 kHz, up from the resource
       block that the synchronisation block's first subcarrier is in. */
    return cell->reference_hz + cell->offset_hz - 120 * subcarrier -
           cell->mib.subcarrier_offset * 15e3 +
           (set->blocks / 2 - set->below) * NR_BLOCK_SUBCARRIERS * subcarrier;
}

int nr_control_find(const float *i_samples, const float *q_samples,
                    size_t pair_count, const struct nr_cell *cell,
                    struct nr_control_look *out, int max) {
    const struct nr_mib *mib = &cell->mib;
    struct nr_control_set set;
    struct occasion times[2 * DIRECTIONS_MAX];
    struct grid g;
    double hz, half;
    long frame;
    int number, each, slots, count = 0;

    if (!cell->reads || !nr_mib_has_sib1(mib) ||
        mib->common_spacing_khz != cell->spacing_khz ||
        nr_control_set_from(cell->spacing_khz, mib->control_set, &set) < 0 ||
        !(each = occasions(&set, mib->search_space, times)))
        return -1;
    g = grid_of(cell->spacing_khz);
    slots = nr_frame_slots(cell->spacing_khz);
    half = set.blocks * NR_BLOCK_SUBCARRIERS / 2 * g.subcarrier_hz;
    hz = middle_of(cell, &set);
    if (fabs(hz) + half > NR_WIDE_RATE_HZ / 2)
        return -1;

    frame = frame_at(&g, cell);
    number = mib->frame_number;
    if (number % 2) {
        frame += FRAME;
        number++;
    }
    while (frame >= 0) {
        frame -= 2 * FRAME;
        number -= 2;
    }
    for (; frame < (long)pair_count; frame += 2 * FRAME, number += 2) {
        int k;

        for (k = 0; k < each && count < max; k++) {
            long at = frame + times[k].slot * g.slot;

            if (at < 0 || at + g.slot > (long)pair_count)
                continue;
            memset(&out[count], 0, sizeof(out[count]));
            out[count].at = (size_t)at;
            out[count].frame_number =
                (number + times[k].slot / slots + 1024) % 1024;
            out[count].slot = times[k].slot % slots;
            out[count].symbol = times[k].symbol;
            look_at(&g, i_samples, q_samples, &set, cell->pci, hz,
                    &out[count++]);
        }
    }
    return count;
}

/* Reference signals to a pair of blocks, counted from the first of the control
   resource set, which is the most that are sure to be sent alike: 38.214
   section 5.1.2.3. And subcarriers from one to the next. */
#define PAIR_DMRS 12
#define SHARED_STEP 2
#define SHARED_DMRS (6 * NR_CONTROL_BLOCKS_MAX)

struct shared_slot {
    float re[NR_SLOT_SYMBOLS][SUBCARRIERS], im[NR_SLOT_SYMBOLS][SUBCARRIERS];
    /* The channel at each reference signal, for each symbol that has them. */
    float h_re[NR_SHARED_DMRS_MAX][SHARED_DMRS];
    float h_im[NR_SHARED_DMRS_MAX][SHARED_DMRS];
};

/*
 * A cell restarts its carrier's phase at every symbol (38.211 section 5.4),
 * and the receiver does not restart its own. What is between one symbol and
 * the next is how far the receiver's has turned meanwhile, and since one
 * crystal runs that and the samples it comes to `centre_hz` over the rate
 * however far out the crystal is.
 */
static void read_slot(const struct grid *g, const float *i_samples,
                      const float *q_samples, const struct nr_shared *shared,
                      const struct nr_control_set *set, size_t at, double hz,
                      double centre_hz, struct shared_slot *s) {
    double turns = fmod(centre_hz / NR_WIDE_RATE_HZ, 1.0);
    int l, k, width = set->blocks * NR_BLOCK_SUBCARRIERS;
    int last = shared->first_symbol + shared->symbols;

    for (l = shared->dmrs[0] < shared->first_symbol ? shared->dmrs[0]
                                                   : shared->first_symbol;
         l < last; l++) {
        double turn = 2.0 * M_PI * fmod(turns * (double)symbol_at(g, l), 1.0);
        float c = (float)cos(turn), t = (float)sin(turn);

        read_subcarriers(g, i_samples, q_samples, at + symbol_at(g, l), hz,
                         width, s->re[l], s->im[l]);
        for (k = 0; k < width; k++) {
            float re = s->re[l][k], im = s->im[l][k];

            s->re[l][k] = re * c - im * t;
            s->im[l][k] = re * t + im * c;
        }
    }
}

/* a * conj(b), onto a sum. */
static void add_against(double sum[2], float a_re, float a_im, float b_re,
                        float b_im) {
    sum[0] += a_re * b_re + a_im * b_im;
    sum[1] += a_im * b_re - a_re * b_im;
}

/* The channel over the whole transmission: one value to a pair of blocks, as it
   would be on the transmission's first subcarrier in the slot's first symbol,
   and how it turns from there. */
struct shared_channel {
    double by_subcarrier, by_symbol;          /* radians */
    float re[SHARED_DMRS / PAIR_DMRS], im[SHARED_DMRS / PAIR_DMRS];
    float fit;
};

static void measure_channel(struct shared_slot *s,
                            const struct nr_shared *shared, int pci, int slot,
                            struct shared_channel *channel) {
    double across[2] = { 0 }, along[2] = { 0 }, energy = 0.0;
    int from = shared->first_block * NR_BLOCK_SUBCARRIERS;
    int first = 6 * shared->first_block;
    int count = 6 * shared->blocks, last = shared->dmrs_count - 1, d, n;

    memset(channel, 0, sizeof(*channel));
    for (d = 0; d <= last; d++) {
        float p_re[SHARED_DMRS], p_im[SHARED_DMRS];
        float *h_re = s->h_re[d], *h_im = s->h_im[d];
        int l = shared->dmrs[d];

        nr_shared_dmrs(shared, pci, slot, l, p_re, p_im);
        for (n = 0; n < count; n++) {
            float re = s->re[l][from + n * SHARED_STEP];
            float im = s->im[l][from + n * SHARED_STEP];

            h_re[n] = re * p_re[n] + im * p_im[n];
            h_im[n] = im * p_re[n] - re * p_im[n];
            if ((first + n) % PAIR_DMRS == 0)
                continue;
            add_against(across, h_re[n], h_im[n], h_re[n - 1], h_im[n - 1]);
            energy += 0.5 * (h_re[n] * h_re[n] + h_im[n] * h_im[n] +
                             h_re[n - 1] * h_re[n - 1] +
                             h_im[n - 1] * h_im[n - 1]);
        }
    }
    channel->fit = energy > 0.0
                       ? (float)(hypot(across[0], across[1]) / energy)
                       : 0.0f;
    channel->by_subcarrier = atan2(across[1], across[0]) / SHARED_STEP;
    if (last > 0) {
        /* Between the last two, which are the fewest symbols apart. */
        for (n = 0; n < count; n++)
            add_against(along, s->h_re[last][n], s->h_im[last][n],
                        s->h_re[last - 1][n], s->h_im[last - 1][n]);
        channel->by_symbol = atan2(along[1], along[0]) /
                             (shared->dmrs[last] - shared->dmrs[last - 1]);
    }
    for (d = 0; d <= last; d++)
        for (n = 0; n < count; n++) {
            double back = -channel->by_subcarrier * n * SHARED_STEP -
                          channel->by_symbol * shared->dmrs[d];
            float cosine = (float)cos(back), sine = (float)sin(back);

            channel->re[(first + n) / PAIR_DMRS] +=
                s->h_re[d][n] * cosine - s->h_im[d][n] * sine;
            channel->im[(first + n) / PAIR_DMRS] +=
                s->h_re[d][n] * sine + s->h_im[d][n] * cosine;
        }
}

int nr_sib1_read(const float *i_samples, const float *q_samples,
                 size_t pair_count, double centre_hz,
                 const struct nr_cell *cell,
                 const struct nr_control_look *look, struct nr_shared_sum *sum,
                 struct nr_sib1_block *out) {
    static _Thread_local struct shared_slot s;
    static _Thread_local float soft[NR_SHARED_SOFT_MAX];
    struct nr_control_set set;
    struct nr_shared shared;
    struct shared_channel channel;
    struct grid g;
    int from, k, l, bit = 0, next = 0;

    memset(out, 0, sizeof(*out));
    if (!look->read || look->assignment.other_information ||
        nr_control_set_from(cell->spacing_khz, cell->mib.control_set,
                            &set) < 0 ||
        nr_shared_from(&look->assignment, cell->mib.first_dmrs_symbol,
                       &shared) < 0)
        return -1;
    g = grid_of(cell->spacing_khz);
    if (look->at + (size_t)g.slot > pair_count)
        return -1;
    read_slot(&g, i_samples, q_samples, &shared, &set, look->at,
              middle_of(cell, &set), centre_hz, &s);
    measure_channel(&s, &shared, cell->pci, look->slot, &channel);
    out->fit = channel.fit;
    out->turn = (float)channel.by_symbol;
    out->count = shared.bits;

    from = shared.first_block * NR_BLOCK_SUBCARRIERS;
    for (l = shared.first_symbol; l < shared.first_symbol + shared.symbols;
         l++) {
        if (next < shared.dmrs_count && l == shared.dmrs[next]) {
            next++;
            continue;
        }
        for (k = 0; k < shared.blocks * NR_BLOCK_SUBCARRIERS; k++) {
            int pair = (from + k) / (PAIR_DMRS * SHARED_STEP);
            double on = channel.by_subcarrier * k + channel.by_symbol * l;
            float cosine = (float)cos(on), sine = (float)sin(on);
            float h_re = channel.re[pair] * cosine - channel.im[pair] * sine;
            float h_im = channel.re[pair] * sine + channel.im[pair] * cosine;
            float re = s.re[l][from + k], im = s.im[l][from + k];

            soft[bit++] = re * h_re + im * h_im;
            soft[bit++] = im * h_re - re * h_im;
        }
    }
    return nr_shared_decode(&shared, cell->pci, soft, sum, out->bits);
}

/* One symbol of a cell, subcarrier by subcarrier of the control resource set: 0
   where it sends nothing. */
struct row {
    float re[SUBCARRIERS], im[SUBCARRIERS];
};

/* How far a neighbour counts towards how a subcarrier arrived, in subcarriers.
   Three recordings of 2 s read the same with anything from 4 to 16, and fewer
   messages with 2 or 1, which follow the weaker cell too. */
#define SMOOTHING 8.0
#define SMOOTHING_REACH 24

/*
 * How each subcarrier sent on arrived, put back to what was `sent` on it: an
 * average over its neighbours, weighted by a Gaussian about the mean delay, so
 * that what another cell sends there is not taken for this one's. Only within
 * its own `run` of subcarriers, since each may be sent in its own direction.
 */
static void as_it_arrived(const struct row *sent, const float *re,
                          const float *im, int width, int run,
                          struct row *out) {
    static _Thread_local float h_re[SUBCARRIERS], h_im[SUBCARRIERS];
    float weight[SMOOTHING_REACH + 1], cosine[SMOOTHING_REACH + 1];
    float sine[SMOOTHING_REACH + 1];
    double across[2] = { 0 }, slope;
    /* A reference signal is on every other subcarrier, and what is sent on all
       of them has those two apart as well. */
    const int step = SHARED_STEP;
    int k, j;

    memset(out, 0, sizeof(*out));
    for (k = 0; k < width; k++) {
        h_re[k] = re[k] * sent->re[k] + im[k] * sent->im[k];
        h_im[k] = im[k] * sent->re[k] - re[k] * sent->im[k];
        if (k % run >= step)
            add_against(across, h_re[k], h_im[k], h_re[k - step],
                        h_im[k - step]);
    }
    slope = atan2(across[1], across[0]) / step;
    for (j = 0; j <= SMOOTHING_REACH; j++) {
        weight[j] = (float)exp(-0.5 * j * j / (SMOOTHING * SMOOTHING));
        cosine[j] = (float)cos(slope * j);
        sine[j] = (float)sin(slope * j);
    }
    for (k = 0; k < width; k++) {
        float a = 0.0f, b = 0.0f, total = 0.0f;
        int first = k / run * run, last = first + run - 1;

        if (sent->re[k] == 0.0f && sent->im[k] == 0.0f)
            continue;
        if (first < k - SMOOTHING_REACH)
            first = k - SMOOTHING_REACH;
        if (last > k + SMOOTHING_REACH)
            last = k + SMOOTHING_REACH;
        for (j = first; j <= last && j < width; j++) {
            int away = abs(k - j);
            float w = weight[away], c = cosine[away];
            float t = j < k ? sine[away] : -sine[away];

            a += w * (h_re[j] * c - h_im[j] * t);
            b += w * (h_re[j] * t + h_im[j] * c);
            total += w * (sent->re[j] * sent->re[j] +
                          sent->im[j] * sent->im[j]);
        }
        out->re[k] = (a * sent->re[k] - b * sent->im[k]) / total;
        out->im[k] = (a * sent->im[k] + b * sent->re[k]) / total;
    }
}

/* Take what was `sent` in one symbol out of the samples, with its prefix but
   for the LONGER samples that some have, which are left.
   `start` and `hz` are read_subcarriers()'s. */
static void remove_symbol(const struct grid *g, float *i_samples,
                          float *q_samples, size_t start, double hz, int width,
                          int run, const struct row *sent) {
    static _Thread_local struct row seen, arrived;
    float re[SYMBOL_MAX] = { 0 }, im[SYMBOL_MAX] = { 0 };
    double step = 2.0 * M_PI * hz / NR_WIDE_RATE_HZ;
    int k, n;

    read_subcarriers(g, i_samples, q_samples, start, hz, width, seen.re,
                     seen.im);
    as_it_arrived(sent, seen.re, seen.im, width, run, &arrived);
    for (k = 0; k < width; k++) {
        int bin = (k - width / 2 + g->symbol) % g->symbol;

        re[bin] = arrived.re[k];
        im[bin] = arrived.im[k];
    }
    lte_fft(re, im, g->symbol, 1);
    /* From where the samples were read, which is `early` into the prefix. */
    for (n = g->early - g->prefix; n < g->symbol + g->early; n++) {
        size_t at = start - (size_t)g->early + (size_t)n;
        float c = (float)cos(step * n), t = (float)sin(step * n);
        int from = (n + g->symbol) % g->symbol;

        i_samples[at] -= re[from] * c - im[from] * t;
        q_samples[at] -= re[from] * t + im[from] * c;
    }
}

static void remove_control(const struct grid *g, float *i_samples,
                           float *q_samples, const struct nr_control_set *set,
                           int pci, double hz,
                           const struct nr_control_look *look) {
    static _Thread_local struct row sent;
    uint8_t in_use[NR_CONTROL_BLOCKS_MAX];
    float soft[NR_CONTROL_SOFT_MAX];
    int width = set->blocks * NR_BLOCK_SUBCARRIERS, l, k, bit = 0;
    int run = NR_ELEMENT_BLOCKS / set->symbols * NR_BLOCK_SUBCARRIERS;

    nr_control_blocks(set, pci, &look->candidate, in_use);
    nr_assignment_encode(&look->assignment, set, pci, &look->candidate, soft);
    for (l = look->symbol; l < look->symbol + set->symbols; l++) {
        float p_re[DMRS_BLOCK * NR_CONTROL_BLOCKS_MAX];
        float p_im[DMRS_BLOCK * NR_CONTROL_BLOCKS_MAX];

        nr_control_dmrs(set, pci, look->slot, l, p_re, p_im);
        memset(&sent, 0, sizeof(sent));
        for (k = 0; k < width; k++) {
            if (!in_use[k / NR_BLOCK_SUBCARRIERS])
                continue;
            if (k % DMRS_STEP == DMRS_FIRST) {
                sent.re[k] = p_re[k / DMRS_STEP];
                sent.im[k] = p_im[k / DMRS_STEP];
            } else {
                sent.re[k] = soft[bit++] * (float)M_SQRT1_2;
                sent.im[k] = soft[bit++] * (float)M_SQRT1_2;
            }
        }
        remove_symbol(g, i_samples, q_samples, look->at + symbol_at(g, l), hz,
                      width, run, &sent);
    }
}

static void remove_shared(const struct grid *g, float *i_samples,
                          float *q_samples, const struct nr_control_set *set,
                          int pci, double hz,
                          const struct nr_control_look *look,
                          const struct nr_shared *shared,
                          const uint8_t *message) {
    static _Thread_local struct row sent;
    static _Thread_local float soft[NR_SHARED_SOFT_MAX];
    int from = shared->first_block * NR_BLOCK_SUBCARRIERS;
    int count = shared->blocks * NR_BLOCK_SUBCARRIERS;
    int l, k, bit = 0, next = 0;

    nr_shared_encode(shared, pci, message, soft);
    for (l = shared->first_symbol; l < shared->first_symbol + shared->symbols;
         l++) {
        memset(&sent, 0, sizeof(sent));
        if (next < shared->dmrs_count && l == shared->dmrs[next]) {
            float p_re[SHARED_DMRS], p_im[SHARED_DMRS];

            next++;
            nr_shared_dmrs(shared, pci, look->slot, l, p_re, p_im);
            for (k = 0; k < count / SHARED_STEP; k++) {
                sent.re[from + SHARED_STEP * k] = p_re[k];
                sent.im[from + SHARED_STEP * k] = p_im[k];
            }
        } else {
            for (k = from; k < from + count; k++) {
                sent.re[k] = soft[bit++] * (float)M_SQRT1_2;
                sent.im[k] = soft[bit++] * (float)M_SQRT1_2;
            }
        }
        remove_symbol(g, i_samples, q_samples, look->at + symbol_at(g, l), hz,
                      set->blocks * NR_BLOCK_SUBCARRIERS,
                      PAIR_DMRS * SHARED_STEP, &sent);
    }
}

int nr_sib1_remove(float *i_samples, float *q_samples, size_t pair_count,
                   const struct nr_cell *cell,
                   const struct nr_control_look *look,
                   const struct nr_sib1_block *block) {
    struct nr_control_set set;
    struct nr_shared shared;
    struct grid g;
    double hz;

    if (!look->read ||
        nr_control_set_from(cell->spacing_khz, cell->mib.control_set,
                            &set) < 0 ||
        nr_shared_from(&look->assignment, cell->mib.first_dmrs_symbol,
                       &shared) < 0 ||
        shared.bits != block->count)
        return -1;
    g = grid_of(cell->spacing_khz);
    if (look->at + (size_t)g.slot > pair_count)
        return -1;
    hz = middle_of(cell, &set);
    remove_control(&g, i_samples, q_samples, &set, cell->pci, hz, look);
    remove_shared(&g, i_samples, q_samples, &set, cell->pci, hz, look, &shared,
                  block->bits);
    return 0;
}
