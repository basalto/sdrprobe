#ifndef NR_LDPC_H
#define NR_LDPC_H

#include <stdint.h>

/*
 * 5G's low-density parity-check code as system information uses it: base graph
 * 2, one code block, two bits to a symbol (38.212 sections 5.3.2 and 5.4.2).
 * Bits and soft bits only, no parity and no scrambling.
 *
 * The code is a table of 42 checks by 52 columns, each entry a turned identity
 * matrix `lift` bits across. The first ten columns are the block, filled out
 * with zeros that are not sent, and the first two are never sent at all.
 */
#define NR_LDPC_COLUMNS 52
#define NR_LDPC_BLOCK_MAX 3840
#define NR_LDPC_CODE_MAX (NR_LDPC_COLUMNS * 384)

struct nr_ldpc {
    int block_bits;
    int lift;                  /* 2 to 384 */
    int set;                   /* which of the eight tables that is in */
};

/* `block_bits` counts the parity on the end. Returns 0, or -1 for a size that
   does not fit in one code block. */
int nr_ldpc_make(struct nr_ldpc *p, int block_bits);

/* The bits sent, which begin at one of four places in the code by `version`
   and go round it as often as there is room for. `count` is even. */
void nr_ldpc_encode(const struct nr_ldpc *p, const uint8_t *block, int version,
                    uint8_t *sent, int count);

/* Soft bits, positive for a 0, added to what `code` holds. The caller clears
   it first. */
void nr_ldpc_add(const struct nr_ldpc *p, const float *soft, int count,
                 int version, float code[NR_LDPC_CODE_MAX]);

/* Returns 1 with a block that satisfies every check, or 0. That is much less
   than a parity over the block: in silence everything satisfies them. */
int nr_ldpc_decode(const struct nr_ldpc *p, const float *code, uint8_t *block);

#endif
