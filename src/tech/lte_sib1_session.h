#ifndef LTE_SIB1_SESSION_H
#define LTE_SIB1_SESSION_H

#include <stddef.h>
#include <stdint.h>

#include "tech/lte_session.h"
#include "tech/lte_sib1.h"
#include "tech/lte_sib1_message.h"

/*
 * One read of System Information Block 1 per cell.
 *
 * lte_session.h finds the cell and believes its Master Information Block;
 * this holds what that established, tries each block for SIB1 until one passes
 * its parity, and then stops, because the message does not change. Another
 * identity forgets everything: a cell's operator must never stand under
 * another cell's name.
 */
struct lte_sib1_session {
    int known;                          /* a cell to read, and how */
    struct lte_control_config cell;
    double frequency_offset_hz;

    int valid;                          /* that cell's message was read */
    struct lte_sib1_message message;

    /* Since the cell became known. */
    uint64_t blocks_tried;
    uint64_t parity_failures;
};

void lte_sib1_session_reset(struct lte_sib1_session *s);

/* Take what lte_session_feed() made of a block. */
void lte_sib1_session_observe(struct lte_sib1_session *s,
                              const struct lte_session *narrow,
                              const struct lte_session_event *event);

/* Try a block at the rate it was sampled at. Returns 1 only for the block that
   gave the message; 0 for every other, including those not tried because the
   rate does not cover the cell or the message is already here. */
int lte_sib1_session_feed(struct lte_sib1_session *s, const float *i_samples,
                          const float *q_samples, size_t pair_count,
                          double sample_rate, struct lte_sib1_work *work);

#endif
