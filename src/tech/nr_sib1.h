#ifndef NR_SIB1_H
#define NR_SIB1_H

#include <stddef.h>
#include <stdint.h>

#include "tech/nr_control.h"
#include "tech/nr_dsp.h"
#include "tech/nr_shared.h"

/*
 * From a 5G cell whose Master Information Block has been read to the bits of
 * its SIB1: first the downlink control information that says how it is sent,
 * then the shared channel it names. What the bits say is nr_sib1_message.h's.
 *
 * The control channel is up to 17.28 MHz wide at either spacing, so this takes
 * one rate for both: twice what the cell search does at 30 kHz, and four times
 * at 15. The search runs on a copy at its own, which lte_decimate() makes.
 */
#define NR_WIDE_RATE_HZ (2 * NR_SAMPLE_RATE_HZ)

/* One look at one place in time where the message may be. */
struct nr_control_look {
    size_t at;                 /* the first sample of the slot */
    int frame_number, slot;
    int symbol;                /* the first one looked at */
    float fit;                 /* 0 to 1: how alike the channel is from one
                                  reference signal to the next, at the best
                                  candidate; the mean of its symbols */
    struct nr_control_candidate candidate;     /* where that was */
    int read;                  /* the parity passed there, and only then is
                                  there an assignment */
    struct nr_assignment assignment;
};

/*
 * Every look the samples have room for, in order of time, for every direction
 * the cell may send in: up to 16 in every other frame. `cell` is what
 * nr_cell_search() and nr_broadcast_read() made of the same samples at their
 * own rate. Returns how many, 0 when none fit, or -1 when the cell has no
 * message read, sends no SIB1 or sends it at another spacing than its block's,
 * is laid out in a way this does not cover, or has a control channel past the
 * edge of what was received.
 */
int nr_control_find(const float *i_samples, const float *q_samples,
                    size_t pair_count, const struct nr_cell *cell,
                    struct nr_control_look *out, int max);

/* SIB1's bits, for nr_sib1_parse(). */
struct nr_sib1_block {
    int count;
    float fit;                 /* as in a look, over the shared channel */
    float turn;                /* radians the channel turned in a symbol */
    uint8_t bits[NR_SHARED_BITS_MAX];
};

/* What a look that read points to. `centre_hz` is where the receiver was
   tuned; `sum`, which may be NULL, is nr_shared_decode()'s. Returns 1 when the
   parity passes, 0 when it does not, and -1 when there is nothing to read or
   its arrangement is one this does not cover. */
int nr_sib1_read(const float *i_samples, const float *q_samples,
                 size_t pair_count, double centre_hz,
                 const struct nr_cell *cell,
                 const struct nr_control_look *look, struct nr_shared_sum *sum,
                 struct nr_sib1_block *out);

/*
 * Take a SIB1 that nr_sib1_read() read out of the samples, and the control
 * message that points to it. Cells of one frequency may send theirs in the same
 * slot and on the same blocks, and then a weaker one's is under the stronger's.
 * The rest of what the cell sends stays. Returns 0, or -1 with nothing changed
 * when `look` and `block` are not of a SIB1 that read.
 */
int nr_sib1_remove(float *i_samples, float *q_samples, size_t pair_count,
                   const struct nr_cell *cell,
                   const struct nr_control_look *look,
                   const struct nr_sib1_block *block);

#endif
