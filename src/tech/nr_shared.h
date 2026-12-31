#ifndef NR_SHARED_H
#define NR_SHARED_H

#include <stdint.h>

#include "tech/nr_control.h"
#include "tech/nr_ldpc.h"

/*
 * The 5G shared channel as it carries SIB1: from what the downlink control
 * information says to which symbols, how many bits and what coding, with no
 * sample in it. 38.214 sections 5.1.2 and 5.1.3, 38.212 section 7.2.
 */

/* System information is never longer: 38.214 section 5.1.3.2. */
#define NR_SHARED_BITS_MAX 2976
#define NR_SHARED_SOFT_MAX (NR_CONTROL_BLOCKS_MAX * 156 * 2)
#define NR_SHARED_DMRS_MAX 3

struct nr_shared {
    int first_block, blocks;   /* within the control resource set */
    int first_symbol, symbols;
    int dmrs[NR_SHARED_DMRS_MAX];              /* symbols with no data */
    int dmrs_count;
    int soft_bits;             /* two to each subcarrier of the others */
    int bits;                  /* of message, its parity not counted */
    int version;
};

/* `first_dmrs_symbol` is the Master Information Block's. Returns 0, or -1 for
   an arrangement this does not cover: scattered blocks, more than two bits to
   a symbol, or reference signals placed by where the transmission begins, which
   38.214 calls mapping type B. */
int nr_shared_from(const struct nr_assignment *assignment,
                   int first_dmrs_symbol, struct nr_shared *out);

/* The reference signal of one symbol, on the even subcarriers of the blocks
   it covers. */
void nr_shared_dmrs(const struct nr_shared *shared, int pci, int slot,
                    int symbol, float *re, float *im);

/* Message to soft bits, +1 for a 0: for taking one out, and for a check. */
void nr_shared_encode(const struct nr_shared *shared, int pci,
                      const uint8_t *message, float *soft);

/*
 * Transmissions of one message, added up. A cell may send SIB1 again from
 * another place in the code, and what begins at two of the four places is not
 * meant to be read alone. Zeroed to begin with; one of another cell or another size starts
 * it over.
 */
struct nr_shared_sum {
    int pci, bits;
    int count;
    float code[NR_LDPC_CODE_MAX];
};

/* Returns 1 with the message when its parity passes: this transmission's, or
   failing that `sum`'s with this one added. `sum` may be NULL. */
int nr_shared_decode(const struct nr_shared *shared, int pci,
                     const float *soft, struct nr_shared_sum *sum,
                     uint8_t *message);

#endif
