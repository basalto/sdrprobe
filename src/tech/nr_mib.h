#ifndef NR_MIB_H
#define NR_MIB_H

#include <stdint.h>

/*
 * 5G's Master Information Block: the broadcast channel's soft bits in, a
 * message out. The Decoder side, as lte_mib.h is for LTE. No samples here.
 *
 * The layers, from the air inwards (38.212 section 7.1):
 *
 *   864 soft bits     one synchronisation block, scrambled by the cell
 *                     identity and the block's index
 *   512 bits          a polar code, repeated to fill the 864
 *   56 bits           24 of them parity
 *   32 bits           the message's 24, and 8 that say when this block is;
 *                     scrambled again, by the frame number
 *
 * It does not name an operator. That is in SIB1, and what this says is whether
 * the cell sends one and where its control channel is.
 */

#define NR_MIB_SOFT_BITS 864
#define NR_MIB_CODE_BITS 512
#define NR_MIB_BLOCK_BITS 56
#define NR_MIB_PAYLOAD_BITS 32
#define NR_MIB_BITS 24

struct nr_mib {
    int frame_number;          /* 0 to 1023 */
    int second_half;           /* the block is in a frame's second 5 ms */
    int block_index;           /* 0 to 7: which direction. Found from the
                                  pilots and not carried in the message */
    int subcarrier_offset;     /* k_SSB, 0 to 31 */
    int common_spacing_khz;    /* 15 or 30: SIB1's subcarriers */
    int first_pilot_symbol;    /* 2 or 3, of the shared channel */
    int control_set;           /* index into 38.213's tables of where SIB1's */
    int search_space;          /* control channel is, 0 to 15 each */
    int barred;
    int same_frequency_allowed;/* a phone barred here may try its neighbours */
};

/* Whether the cell sends SIB1, which is where an operator would be. A cell
   that only adds capacity to LTE need not, and says so with an offset past
   the last one that can be meant (38.213 section 4.1). */
#define NR_MIB_LAST_OFFSET 23
static inline int nr_mib_has_sib1(const struct nr_mib *mib) {
    return mib->subcarrier_offset <= NR_MIB_LAST_OFFSET;
}

/* Message to 864 bits as +1 for a 0 and -1 for a 1, for a check. */
void nr_mib_encode(const struct nr_mib *mib, int pci,
                   float soft[NR_MIB_SOFT_BITS]);

/* Soft bits, positive for a 0, to a message. `block_index` is the pilots'.
   Returns 1 when the parity passes, and `mib` is filled only then. */
int nr_mib_decode(const float soft[NR_MIB_SOFT_BITS], int pci, int block_index,
                  struct nr_mib *mib);

/* The same cell saying the same thing: every field but when. */
int nr_mib_same_cell(const struct nr_mib *a, const struct nr_mib *b);

#endif
