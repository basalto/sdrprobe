#ifndef LTE_SIB1_MESSAGE_H
#define LTE_SIB1_MESSAGE_H

#include <stddef.h>
#include <stdint.h>

#include "tech/si_schedule.h"

/*
 * What System Information Block 1 says: whose cell this is (36.331 section
 * 6.2.2, SystemInformationBlockType1).
 *
 * The first message here with no fixed layout. ASN.1's unaligned packed
 * encoding gives a field the bits its range needs, puts a presence bit in
 * front of an optional one and a length in front of a list, and aligns
 * nothing, so every field's place depends on those before it.
 *
 * It takes the bits of a block that has passed CRC-24A, and refuses any that
 * do not add up to this message.
 */

#define LTE_PLMN_MAX 6

struct lte_plmn {
    char mcc[4];
    char mnc[4];          /* two digits or three, and "01" is not "001" */
    int reserved;         /* cell kept for the operator's own use */
};

struct lte_sib1_message {
    int plmn_count;
    struct lte_plmn plmn[LTE_PLMN_MAX];
    int tracking_area;            /* 16 bits */
    uint32_t cell_identity;       /* 28 bits */
    int barred;
    /*
     * The band the cell says it is in. It is read for what it proves: it
     * comes after every field above, so a reader that lost its place in any
     * of them is most unlikely to land on the band the receiver is tuned to.
     */
    int band;
    /* The cell's other system information. Unread, the rest still stands. */
    struct si_schedule schedule;
};

/* Returns 1 with `out` filled, or 0. `bits` is one bit a byte. */
int lte_sib1_parse(const uint8_t *bits, int count,
                   struct lte_sib1_message *out);

/* Its operators for a person to read, `before` ahead of each country code and
   `between` it and the network's: "268 / 01, 268 / 06 (reserved)". */
void lte_sib1_operators(const struct lte_sib1_message *m, const char *before,
                        const char *between, char *out, size_t cap);

#endif
