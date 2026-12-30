#include "tech/nr_sib1.h"

#include <math.h>
#include <string.h>

#include "tech/lte_dsp.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* At the wide rate: 1024 subcarriers of 30 kHz, a 72-sample prefix, and 16
   samples more on the first symbol of a slot. */
#define SYMBOL 1024
#define STEP 1096
#define FIRST_SYMBOL 88
#define SLOT 15360
#define FRAME (NR_FRAME_SLOTS * SLOT)
/* Begin a symbol this far into its prefix, as the broadcast channel does. */
#define EARLY 16

#define SUBCARRIERS (NR_CONTROL_BLOCKS_MAX * NR_BLOCK_SUBCARRIERS)
/* A reference signal on subcarriers 1, 5 and 9 of each block. */
#define DMRS_STEP 4
#define DMRS_FIRST 1
#define DMRS_BLOCK 3
/* A cell in this band sends in up to eight directions. */
#define DIRECTIONS 8
/* Subcarriers either side that a channel estimate is made from. */
#define CHANNEL_REACH 14

/* Where symbol `l` of a slot begins, past its prefix. */
static size_t symbol_at(int l) {
    return FIRST_SYMBOL + (size_t)l * STEP;
}

/* The first sample of the frame that the block read was in, which may be
   before the samples begin. */
static long frame_at(const struct nr_cell *cell) {
    /* Two blocks to a slot, from its third symbol and its ninth: case C of
       38.213 section 4.1. */
    int index = cell->mib.block_index;
    int slot = index / 2 + (cell->mib.second_half ? NR_FRAME_SLOTS / 2 : 0);
    int symbol = index % 2 ? 8 : 2;

    return lround(cell->at_seconds * NR_WIDE_RATE_HZ) +
           (long)cell->mib_period * 2 * FRAME - (long)slot * SLOT -
           (long)symbol_at(symbol);
}

struct symbol {
    float re[SUBCARRIERS], im[SUBCARRIERS];
    /* The channel at each reference signal. */
    float h_re[DMRS_BLOCK * NR_CONTROL_BLOCKS_MAX];
    float h_im[DMRS_BLOCK * NR_CONTROL_BLOCKS_MAX];
};

/* `hz` is the middle of the set, from the tuned centre. */
static void read_symbol(const float *i_samples, const float *q_samples,
                        size_t start, double hz,
                        const struct nr_control_set *set, int pci, int slot,
                        int l, struct symbol *s) {
    float x[SYMBOL], y[SYMBOL];
    float p_re[DMRS_BLOCK * NR_CONTROL_BLOCKS_MAX];
    float p_im[DMRS_BLOCK * NR_CONTROL_BLOCKS_MAX];
    int width = set->blocks * NR_BLOCK_SUBCARRIERS, k, n;

    nr_take_out(i_samples, q_samples, start - EARLY, start - EARLY,
                hz / NR_WIDE_RATE_HZ, x, y, SYMBOL);
    lte_fft(x, y, SYMBOL, 0);
    for (k = 0; k < width; k++) {
        int bin = (k - width / 2 + SYMBOL) % SYMBOL;

        s->re[k] = x[bin];
        s->im[k] = y[bin];
    }
    nr_control_dmrs(set, pci, slot, l, p_re, p_im);
    for (n = 0; n < DMRS_BLOCK * set->blocks; n++) {
        k = DMRS_FIRST + n * DMRS_STEP;
        s->h_re[n] = s->re[k] * p_re[n] + s->im[k] * p_im[n];
        s->h_im[n] = s->im[k] * p_re[n] - s->re[k] * p_im[n];
    }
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
    /* Reference signals in a run. */
    int run = NR_ELEMENT_BLOCKS / set->symbols * DMRS_BLOCK;
    double sum_re = 0.0, sum_im = 0.0, energy = 0.0, slope;
    int l, n, k, j, out = 0;

    nr_control_blocks(set, pci, candidate, in_use);
    for (l = 0; l < set->symbols; l++)
        for (n = 0; n < DMRS_BLOCK * set->blocks; n++) {
            const struct symbol *s = &symbols[l];
            float a = s->h_re[n], b = s->h_im[n];

            if (!in_use[n / DMRS_BLOCK])
                continue;
            if (n % run == 0)
                continue;
            energy += 0.5 * (a * a + b * b + s->h_re[n - 1] * s->h_re[n - 1] +
                             s->h_im[n - 1] * s->h_im[n - 1]);
            sum_re += a * s->h_re[n - 1] + b * s->h_im[n - 1];
            sum_im += b * s->h_re[n - 1] - a * s->h_im[n - 1];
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
            soft[out++] = s->re[k] * re + s->im[k] * im;
            soft[out++] = s->im[k] * re - s->re[k] * im;
        }
    return energy > 0.0 ? (float)(hypot(sum_re, sum_im) / energy) : 0.0f;
}

static void look_at(const float *i_samples, const float *q_samples,
                    const struct nr_control_set *set, int pci, double hz,
                    struct nr_control_look *look) {
    struct symbol symbols[NR_CONTROL_SYMBOLS_MAX];
    struct nr_control_candidate candidates[NR_CONTROL_CANDIDATES_MAX];
    int count = nr_control_candidates(set, candidates), l, k;

    for (l = 0; l < set->symbols; l++)
        read_symbol(i_samples, q_samples,
                    look->at + symbol_at(look->symbol + l), hz, set, pci,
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
    int slot;                  /* from the start of an even frame, 0 to 39 */
    int symbol;
};

/* A cell sends the message once in each direction it transmits in, and which
   of them was read says nothing about which is heard here. So this is every
   one of them, in order of time and each once. Returns how many. */
static int occasions(const struct nr_control_set *set, int search_space,
                     struct occasion out[2 * DIRECTIONS]) {
    int count = 0, k, n;

    /* Each may be in the slot named or the one after it. */
    for (k = 0; k < 2 * DIRECTIONS; k++) {
        struct nr_control_time when;
        struct occasion o;

        if (nr_control_time_from(search_space, k / 2, set, &when) < 0)
            return 0;
        o.slot = when.slot + when.odd_frame * NR_FRAME_SLOTS + k % 2;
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

int nr_control_find(const float *i_samples, const float *q_samples,
                    size_t pair_count, const struct nr_cell *cell,
                    struct nr_control_look *out, int max) {
    const struct nr_mib *mib = &cell->mib;
    struct nr_control_set set;
    struct occasion times[2 * DIRECTIONS];
    double hz, half;
    long frame;
    int number, each, count = 0;

    if (!cell->reads || !nr_mib_has_sib1(mib) ||
        mib->common_spacing_khz != 30 ||
        nr_control_set_from(mib->control_set, &set) < 0 ||
        !(each = occasions(&set, mib->search_space, times)))
        return -1;
    /* The offset is counted in subcarriers of 15 kHz, up from the resource
       block that the synchronisation block's first subcarrier is in. */
    half = set.blocks * NR_BLOCK_SUBCARRIERS / 2 * NR_SUBCARRIER_HZ;
    hz = cell->reference_hz + cell->offset_hz - 120 * NR_SUBCARRIER_HZ -
         mib->subcarrier_offset * NR_SUBCARRIER_HZ / 2 -
         set.below * NR_BLOCK_SUBCARRIERS * NR_SUBCARRIER_HZ + half;
    if (fabs(hz) + half > NR_WIDE_RATE_HZ / 2)
        return -1;

    frame = frame_at(cell);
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
            long at = frame + (long)times[k].slot * SLOT;

            if (at < 0 || (size_t)at + SLOT > pair_count)
                continue;
            memset(&out[count], 0, sizeof(out[count]));
            out[count].at = (size_t)at;
            out[count].frame_number =
                (number + times[k].slot / NR_FRAME_SLOTS + 1024) % 1024;
            out[count].slot = times[k].slot % NR_FRAME_SLOTS;
            out[count].symbol = times[k].symbol;
            look_at(i_samples, q_samples, &set, cell->pci, hz, &out[count++]);
        }
    }
    return count;
}
