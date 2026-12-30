#ifndef NR_SIB1_H
#define NR_SIB1_H

#include <stddef.h>

#include "tech/nr_control.h"
#include "tech/nr_dsp.h"

/*
 * From a 5G cell whose Master Information Block has been read to the downlink
 * control information that says how its SIB1 is sent. It stops
 * there: SIB1 itself is on the shared channel, under a code nothing here reads
 * yet.
 *
 * The control channel is up to 17.28 MHz wide, so this takes twice the rate
 * the cell search does. The search runs on a copy at half of it, which
 * lte_decimate() makes.
 */
#define NR_WIDE_RATE_HZ (2 * NR_SAMPLE_RATE_HZ)

/* One look at one place in time where the message may be. */
struct nr_control_look {
    size_t at;                 /* the first sample of the slot */
    int frame_number, slot;
    int symbol;                /* the first one looked at */
    float fit;                 /* 0 to 1: how alike the channel is from one
                                  reference signal to the next, at the best
                                  candidate */
    struct nr_control_candidate candidate;     /* where that was */
    int read;                  /* the parity passed there, and only then is
                                  there an assignment */
    struct nr_assignment assignment;
};

/*
 * Every look the samples have room for, in order of time, for every direction
 * the cell may send in: up to 16 in every other frame. `cell` is what
 * nr_cell_search() and nr_broadcast_read() made of the same samples at half
 * the rate. Returns how many, 0 when none fit, or -1 when the cell has no
 * message read, sends no SIB1, is laid out in a way this does not cover, or
 * has a control channel past the edge of what was received.
 */
int nr_control_find(const float *i_samples, const float *q_samples,
                    size_t pair_count, const struct nr_cell *cell,
                    struct nr_control_look *out, int max);

#endif
