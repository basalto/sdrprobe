#ifndef NR_POLAR_H
#define NR_POLAR_H

#include <stdint.h>

/*
 * 5G's polar code with its parity, as the downlink's two short messages use
 * it: the Master Information Block and downlink control information (38.212
 * sections 5.1, 5.3.1 and 5.4.1). Bits and soft bits only, no scrambling.
 *
 * The code is always 512 bits here. That is what the standard comes to for a
 * block of 36 to 164 bits sent in 289 or more, and nr_polar_make() refuses
 * anything else, along with a rate so high that the code would be shortened.
 */

#define NR_POLAR_CODE_BITS 512
#define NR_POLAR_BLOCK_MAX 164
#define NR_PARITY_BITS 24

struct nr_polar {
    int block_bits;            /* parity included */
    int sent_bits;
    /* The places of 512 that carry something, ascending, and which bit of the
       block is in each. */
    uint16_t carrying[NR_POLAR_BLOCK_MAX];
    uint8_t spread[NR_POLAR_BLOCK_MAX];
};

/* The 24-bit parity of `bits`, going on from `parity`. */
uint32_t nr_parity(const uint8_t *bits, int count, uint32_t parity);

/* Returns 0, or -1 for a size this does not cover. */
int nr_polar_make(struct nr_polar *p, int block_bits, int sent_bits);

/* `block` with its parity already on it to `sent_bits` bits. */
void nr_polar_encode(const struct nr_polar *p, const uint8_t *block,
                     uint8_t *sent);

/* Soft bits, positive for a 0, to a block whose parity comes to nothing when
   the register begins at `parity` and the block's last 16 bits had `mask` on
   them. Returns 1 with it, the mask taken off, or 0.

   The parity does not settle whose a message is. Eight answers are tried, and
   for some masks the message with the mask on it is one of the likely ones: a
   63-bit block sent under another address passed as 0xffff for 6 to 9 of the
   65535 others, with no noise at all. */
int nr_polar_decode(const struct nr_polar *p, const float *soft,
                    uint32_t parity, uint16_t mask, uint8_t *block);

#endif
