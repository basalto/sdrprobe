#ifndef NR_CONTROL_H
#define NR_CONTROL_H

#include <stdint.h>

/*
 * Where a 5G cell says how SIB1 is sent, and what it says there: the layout
 * and coding of control resource set 0, with no sample in it. nr_sib1.c turns
 * samples into the soft bits this reads.
 *
 * Two four-bit fields of the Master Information Block say where. `control_set`
 * is a shape in frequency and time, `search_space` the slots to look in.
 * Covered are a 30 kHz block with 30 kHz for SIB1, which is what band n78 uses,
 * and a 15 kHz one with 15, as in bands n1 and n28 (38.213 section 13).
 */

#define NR_BLOCK_SUBCARRIERS 12
#define NR_SLOT_SYMBOLS 14
#define NR_CONTROL_BLOCKS_MAX 96
#define NR_CONTROL_SYMBOLS_MAX 3

/* Half a millisecond each at 30 kHz, and a whole one at 15. */
static inline int nr_frame_slots(int spacing_khz) {
    return 10 * spacing_khz / 15;
}

struct nr_control_set {
    int blocks;                /* resource blocks wide */
    int symbols;
    int below;                 /* blocks from its first to the one that holds
                                  the synchronisation block's first */
    int spacing_khz;           /* of its subcarriers, and of the block's */
};

/* Returns 0, or -1 for a number that means nothing or another spacing. */
int nr_control_set_from(int spacing_khz, int control_set,
                        struct nr_control_set *out);

/* When the control channel for one synchronisation block is sent: in `slot` of
   every other frame, the odd ones if `odd_frame`, and in the slot after. */
struct nr_control_time {
    int slot;                  /* of the frame, from 0 */
    int odd_frame;
    int symbol;                /* the first one in the slot */
};

int nr_control_time_from(int search_space, int block_index,
                         const struct nr_control_set *set,
                         struct nr_control_time *out);

/*
 * A message takes 4, 8 or 16 control channel elements of 72 subcarriers, 54 of
 * them for the message and the rest reference signals. Elements are scattered
 * over the set by the cell's identity.
 */
#define NR_ELEMENT_BITS 108
#define NR_ELEMENT_BLOCKS 6        /* resource blocks times symbols */
#define NR_CONTROL_SOFT_MAX (16 * NR_ELEMENT_BITS)

struct nr_control_candidate {
    int elements;              /* 4, 8 or 16 */
    int first;
};

/* Every place a message may be, most elements first. Returns how many. */
#define NR_CONTROL_CANDIDATES_MAX 7
int nr_control_candidates(const struct nr_control_set *set,
                          struct nr_control_candidate *out);

/* Which resource blocks of the set a candidate is in, one flag each: the same
   in every symbol of it. */
void nr_control_blocks(const struct nr_control_set *set, int pci,
                       const struct nr_control_candidate *candidate,
                       uint8_t in_use[NR_CONTROL_BLOCKS_MAX]);

/* The reference signal of one symbol, on subcarriers 1, 5 and 9 of every
   block of the set. */
void nr_control_dmrs(const struct nr_control_set *set, int pci, int slot,
                     int symbol, float *re, float *im);

/*
 * Downlink control information format 1_0, as system information uses it: how
 * the shared channel carries the message.
 */
struct nr_assignment {
    int first_block, blocks;   /* of the shared channel, within the set */
    int time_allocation;       /* 0 to 15, a row of 38.214's tables */
    int interleaved;           /* the blocks are scattered */
    int modulation_coding;     /* 0 to 31, a row of 38.214's tables */
    int redundancy_version;
    int other_information;     /* 1: a message other than SIB1 */
    int reserved;              /* 15 bits that ought to be 0 */
};

/* Message to soft bits, +1 for a 0: for taking one out, and for a check. */
void nr_assignment_encode(const struct nr_assignment *assignment,
                          const struct nr_control_set *set, int pci,
                          const struct nr_control_candidate *candidate,
                          float *soft);

/* Returns 1 when the parity passes under system information's own address and
   the blocks named fit, and `out` is filled only then. */
int nr_assignment_decode(const float *soft, const struct nr_control_set *set,
                         int pci, const struct nr_control_candidate *candidate,
                         struct nr_assignment *out);

#endif
