#ifndef NR_SIB1_MESSAGE_H
#define NR_SIB1_MESSAGE_H

#include <stdint.h>

#include "tech/si_schedule.h"

/*
 * What 5G's System Information Block 1 says: whose cell this is (38.331
 * section 6.2.2). Unaligned packed encoding, as LTE's is, so every field's
 * place depends on those before it.
 *
 * It takes the bits of a block whose parity has passed, and refuses any that
 * do not add up to this message.
 */

#define NR_PLMN_MAX 12

struct nr_plmn {
    char mcc[4];
    char mnc[4];               /* two digits or three */
    int tracking_area;         /* 24 bits, or -1 when none is given */
    uint64_t cell_identity;    /* 36 bits */
    int reserved;              /* kept for the operator's own use */
};

struct nr_sib1_message {
    int plmn_count;
    struct nr_plmn plmn[NR_PLMN_MAX];
    /*
     * The first band the cell says it is in, or 0 when the message does not
     * get that far or puts something this does not follow ahead of it. It
     * comes after everything above, so a reader that had lost its place would
     * hardly land on the band the receiver is tuned to.
     */
    int band;
    /* The cell's other system information, on the same terms. `read` with no
       messages is a cell that lists none. */
    struct si_schedule schedule;
};

int nr_sib1_parse(const uint8_t *bits, int count, struct nr_sib1_message *out);

#endif
