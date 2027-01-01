#ifndef NR_DSP_H
#define NR_DSP_H

#include <stddef.h>

#include "tech/nr_mib.h"

/*
 * 5G NR cell search: the synchronisation block, down to a physical cell
 * identity, and the soft bits of the broadcast channel around it, which
 * nr_mib.c reads.
 *
 * A block is four symbols of 240 subcarriers; the primary sequence is in the
 * first and the secondary in the third, each on the 127 subcarriers around the
 * block's reference frequency. Its subcarriers are 30 kHz apart, as in band
 * n78, or 15, as in most bands below 3 GHz. A block of 30 lasts 143
 * microseconds and a direction is sent once every 20 ms, which is why a survey
 * does not see it.
 *
 * Samples are taken at 512 to a symbol, so a block of either spacing is the
 * same samples, at 15.36 MS/s or at 7.68. Only the period differs.
 *
 * The sequences are 38.211 section 7.4.2, checked against srsRAN's
 * `pss_nr.c` and `sss_nr.c`.
 */

/* 512 subcarriers of 30 kHz. */
#define NR_SAMPLE_RATE_HZ 15360000
#define NR_SUBCARRIER_HZ 30000.0
#define NR_SYMBOL_SAMPLES 512

/* The same for a spacing of 15 or 30 kHz. */
static inline int nr_rate_hz(int spacing_khz) {
    return NR_SYMBOL_SAMPLES * 1000 * spacing_khz;
}
static inline size_t nr_period_samples(int spacing_khz) {
    return (size_t)nr_rate_hz(spacing_khz) / 50;
}
/* The directions a cell can send its block in, in the bands nr_scan.h has
   (38.213 section 4.1). */
static inline int nr_block_count(int spacing_khz) {
    return spacing_khz == 15 ? 4 : 8;
}

/* From the start of the primary symbol to the start of the secondary: two
   symbols, each with its 36-sample prefix. */
#define NR_PSS_TO_SSS 1096
#define NR_SEQUENCE_LENGTH 127
#define NR_PERIOD_SAMPLES 307200
#define NR_PCI_COUNT 1008

/* How many 20 ms periods are added up. Fewer are used if fewer are handed in;
   more than this are left alone. */
#define NR_MAX_PERIODS 5

struct nr_cell {
    int pci;
    int spacing_khz;       /* of its block's subcarriers, 15 or 30 */
    double reference_hz;   /* where its block is, from the tuned centre */
    double offset_hz;      /* how far off that the block really was: good to
                              about 450 Hz for a cell as strong as the noise,
                              and to a few kilohertz for a weak one */
    double at_seconds;     /* into a 20 ms period, from the first sample */
    float pss;             /* 0 to 1: how much of the symbol is the sequence */
    float sss;             /* the same for the identity's own sequence */
    float sss_next;        /* and for the best of the other 335 */
    int periods;           /* how many were added up */
    int reads;             /* of those, how many had their broadcast read */
    struct nr_mib mib;     /* and what the last of them said */
    int mib_period;        /* which period that was, from 0 */
};

/* Either sequence, as +1 and -1, lowest subcarrier first. */
void nr_pss_sequence(int n_id_2, float *values);
void nr_sss_sequence(int n_id_1, int n_id_2, float *values);

/* A symbol's samples from `start` with a frequency taken out. The rotation is
   measured from `origin`, so two symbols of a block keep the phase between
   them. */
void nr_take_out(const float *i_samples, const float *q_samples, size_t start,
                 size_t origin, double cycles_a_sample, float *re, float *im,
                 int count);

/* Whether the best identity stands clear of the next. */
int nr_identity_stands(const struct nr_cell *cell);

/*
 * The broadcast channel of the cell's block in one period, as soft bits.
 * Returns the block's index, which its demodulation reference signal
 * carries, or -1 when it runs past the samples. `fit` is told how alike the
 * channel is from one of those to the next, 0 to 1: about 0.1 when there is no
 * block here.
 */
int nr_broadcast_soft(const float *i_samples, const float *q_samples,
                      size_t pair_count, const struct nr_cell *cell,
                      int period, float soft[NR_MIB_SOFT_BITS], float *fit);

/* Read the broadcast of every period the cell was found in, into its `reads`
   and `mib`. Returns `reads`. */
int nr_broadcast_read(const float *i_samples, const float *q_samples,
                      size_t pair_count, struct nr_cell *cell);

/*
 * Every cell with a synchronisation block at one of `reference_hz`, which are
 * offsets from the tuned centre. Samples are at nr_rate_hz(spacing_khz) and
 * unbroken.
 * Strongest first; returns how many, or -1 for less than one period or no
 * memory.
 *
 * `refused`, when it is not NULL, is told about the best identity that did not
 * stand, which is what a threshold is chosen from.
 */
int nr_cell_search(const float *i_samples, const float *q_samples,
                   size_t pair_count, int spacing_khz,
                   const double *reference_hz, int reference_count,
                   struct nr_cell *out, int max, struct nr_cell *refused);

/* A cell heard before, and the reference it was heard at. */
struct nr_known_cell {
    int pci;
    double reference_hz;
};

/*
 * The cells of nr_cell_search(), and those it passes by: cells of one mast send
 * their block at the same instant, and a weaker one's is then under the
 * stronger's and stands clear of nothing. So at the place of each cell found
 * this asks for the likeliest identity of each other root and for the `known`
 * ones, and goes by whether the broadcast reads, which chance does not.
 * One found that way has the offset of the cell it is beside.
 *
 * All have what their broadcast says, whether it read or not. Returns how many,
 * or -1 for what nr_cell_search() refuses.
 */
int nr_cell_search_all(const float *i_samples, const float *q_samples,
                       size_t pair_count, int spacing_khz,
                       const double *reference_hz, int reference_count,
                       const struct nr_known_cell *known, int known_count,
                       struct nr_cell *out, int max);

/*
 * What the samples look like where a cell was found: its strength, and what
 * the 5G view's charts draw. The broadcast's parts are from the period last
 * read, or the first when none was.
 */
#define NR_PROFILE_COUNT 193       /* the peak, and 96 samples either side */
#define NR_N_ID_1_COUNT 336
#define NR_SYNC_BLOCK_SUBCARRIERS 240
#define NR_BROADCAST_ELEMENTS (NR_MIB_SOFT_BITS / 2)

struct nr_measure {
    int valid;
    /* The reference signal's power on one subcarrier, against a full-scale
       sample: only what is the same four subcarriers on, so noise and other
       cells are not in it. */
    float level_dbfs;
    float snr_db;              /* and that over all the rest */
    float profile[NR_PROFILE_COUNT];     /* the primary's score by place */
    float identity[NR_N_ID_1_COUNT];     /* the secondary's, by N_ID_1 */
    float index_fit[NR_MIB_BLOCKS];      /* the reference signal's, by index */
    float channel_db[NR_SYNC_BLOCK_SUBCARRIERS];     /* about its mean */
    float element_i[NR_BROADCAST_ELEMENTS];         /* the channel taken out */
    float element_q[NR_BROADCAST_ELEMENTS];
};

/* Returns `out->valid`: 0 when no whole block of the cell is in the samples,
   or there is no memory. */
int nr_cell_measure(const float *i_samples, const float *q_samples,
                    size_t pair_count, float full_scale,
                    const struct nr_cell *cell, struct nr_measure *out);

#endif
