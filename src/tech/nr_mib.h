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
 *   32 bits           the message's 24, and 8 of timing and of the offset's
 *                     top bit; scrambled again, by the frame number
 *
 * It does not name an operator. That is in SIB1, and what this says is whether
 * the cell sends one and where its control channel is.
 */

#define NR_MIB_SOFT_BITS 864
#define NR_MIB_BLOCK_BITS 56
#define NR_MIB_PAYLOAD_BITS 32
#define NR_MIB_BLOCKS 8            /* a period, below 6 GHz */

struct nr_mib {
    int frame_number;          /* 0 to 1023 */
    int second_half;           /* the block is in a frame's second 5 ms */
    int block_index;           /* 0 to 7: which direction. The reference
                                  signal says it, and not the message */
    int subcarrier_offset;     /* k_SSB, 0 to 31 */
    int common_spacing_khz;    /* 15 or 30: SIB1's subcarriers */
    int first_dmrs_symbol;     /* 2 or 3, of the shared channel */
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

/*
 * Where that offset says another block has one (38.213 section 13), in steps
 * of the raster from this block. NR_NEAR_AT is one place, `from`; NR_NEAR_NONE
 * is none between `from` and `to`; and NR_NEAR_UNSAID is no word on it.
 */
enum nr_near { NR_NEAR_UNSAID, NR_NEAR_AT, NR_NEAR_NONE };

static inline enum nr_near nr_mib_near(const struct nr_mib *mib, int *from,
                                       int *to) {
    int k = mib->subcarrier_offset;
    int said = 16 * mib->control_set + mib->search_space;

    *from = *to = 0;
    if (k >= 24 && k <= 26) {
        *from = *to = (k - 24) * 256 + said + 1;
        return NR_NEAR_AT;
    }
    if (k >= 27 && k <= 29) {
        *from = *to = -((k - 27) * 256 + said + 1);
        return NR_NEAR_AT;
    }
    if (k != 31 || !said)
        return NR_NEAR_UNSAID;
    *from = -mib->control_set;
    *to = mib->search_space;
    return NR_NEAR_NONE;
}

/* Message to 864 bits as +1 for a 0 and -1 for a 1, for a check. */
void nr_mib_encode(const struct nr_mib *mib, int pci,
                   float soft[NR_MIB_SOFT_BITS]);

/* Soft bits, positive for a 0, to a message. `block_index` is
   nr_broadcast_soft()'s.
   Returns 1 when the parity passes, and `mib` is filled only then. */
int nr_mib_decode(const float soft[NR_MIB_SOFT_BITS], int pci, int block_index,
                  struct nr_mib *mib);

#endif
