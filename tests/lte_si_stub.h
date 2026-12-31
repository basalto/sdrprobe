#ifndef LTE_SI_STUB_H
#define LTE_SI_STUB_H

/* The reader of the messages after SIB1, for a suite that is not about it: a
   clock that is always set, and `si_arrives` copies of SIB2 in a block. */

#include <string.h>

#include "tech/lte_si_message.h"
#include "tech/lte_sib1.h"

static int si_arrives;

int lte_si_clock_set(struct lte_si_clock *clock,
                     const struct lte_sib1_samples *in,
                     const struct lte_sib1_block *block) {
    (void)in; (void)block;
    return clock->set = 1;
}

void lte_si_clock_follow(struct lte_si_clock *clock,
                         const struct lte_sib1_samples *in) {
    (void)clock; (void)in;
}

/* SIB2 is the only one that comes. */
int lte_si_find(const struct lte_sib1_samples *in,
                const struct lte_control_config *cfg,
                const struct lte_sib1_others *others,
                double frequency_offset_hz, struct lte_si_clock *clock,
                const uint8_t wanted[LTE_SI_SUBFRAMES],
                struct lte_sib1_work *work, struct lte_si_found *found) {
    (void)in; (void)cfg; (void)others; (void)frequency_offset_hz; (void)clock;
    (void)wanted; (void)work;
    memset(found, 0, sizeof(*found));
    found->count = si_arrives;
    return si_arrives;
}

int lte_si_parse(const uint8_t *bits, int count, struct lte_si_message *out) {
    (void)bits; (void)count;
    memset(out, 0, sizeof(*out));
    out->has_sib2 = 1;
    return 1;
}

const char *lte_si_state_name(enum lte_si_state state) {
    (void)state;
    return "";
}

#endif
